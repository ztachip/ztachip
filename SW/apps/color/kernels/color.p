//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except IN compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to IN writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

// Pixel workers for color.m. The copy kernels address shared input
// and output independently. A thread starts at 3*tid for interleaved
// RGB and at tid for the first split plane. The plane spacing in these
// local vectors is the thread count. The MCORE descriptors determine
// the full image pitch and clip the final tile.
//
// Keep the color order explicit. A pure interleave-to-split operation
// must preserve all three bytes. BGR reversal, luminance conversion
// and YUYV arithmetic use separate entries. The CNN normalization maps
// belong to the subsequent pack, so the resize filter still sees RGB
// samples in the original unsigned range.

#include "../../../base/zta.h"
#include "color.h"

_share vint16 yuyv2rgb::yuyv[PIXEL_PER_THREAD*YUYV_PIXEL_SIZE*NUM_THREAD_PER_CORE];

_share vint16 yuyv2rgb::rgb[PIXEL_PER_THREAD*RGB_PIXEL_SIZE*NUM_THREAD_PER_CORE];
vint32 yuyv2rgb::red[PIXEL_PER_THREAD];
vint32 yuyv2rgb::blue[PIXEL_PER_THREAD];
vint32 yuyv2rgb::green[PIXEL_PER_THREAD];
vint16 *yuyv2rgb::p1;
vint16 *yuyv2rgb::p2;

// The two initializers point p1 at tid's four-byte YUYV pair in each
// lane. Interleaved output reserves two consecutive triples per thread.

_kernel_ void yuyv2rgb::init_interleave() {
   int idx;
   idx=tid*(PIXEL_PER_THREAD*YUYV_PIXEL_SIZE);
   p1=&yuyv[idx];
   idx=tid*PIXEL_PER_THREAD*RGB_PIXEL_SIZE;
   p2=&rgb[idx];
}

// Split output starts at pixel 2*tid of plane zero. Each plane has 32 pixels.

_kernel_ void yuyv2rgb::init_split() {
   int idx;
   idx=tid*(PIXEL_PER_THREAD*YUYV_PIXEL_SIZE);
   p1=&yuyv[idx];
   idx=tid*PIXEL_PER_THREAD;
   p2=&rgb[idx];
}

// Center U and V and form the three signed Q9 chroma corrections.
// Round each by adding 256 before shifting by nine. The final workers
// add each pixel's own Y and place the channels directly in output order.
// color.m applies the SPU mapping when these values leave the core.

_kernel_ void yuyv2rgb::convert() {
   int i;
   vint16 u,v,g;

   u=p1[1]-128;
   v=p1[3]-128;
#pragma unroll
   for(i=0;i < PIXEL_PER_THREAD;i++) {
      red[i]=583*v;
      red[i]=red[i]+256;
      red[i] = red[i] >> 9;

      green[i]=-202*u;
      green[i]=green[i]-297*v;
      green[i]=green[i]+256;
      green[i] = green[i] >> 9;

      blue[i]=1040*u;
      blue[i]=blue[i]+256;
      blue[i] = blue[i] >> 9;
   }
}

// Write adjacent B,G,R triples for the two pixels.

_kernel_ void yuyv2rgb::final_bgr_interleave() {
   int i;
   for(i=0;i < PIXEL_PER_THREAD;i++) {
      p2[RGB_PIXEL_SIZE*i+2] = red[i]+p1[2*i];

      p2[RGB_PIXEL_SIZE*i+1]=green[i]+p1[2*i];

      p2[RGB_PIXEL_SIZE*i]=blue[i]+p1[2*i];   
   }
}

// Write separate B, G and R planes.

_kernel_ void yuyv2rgb::final_bgr_split() {
   int i;
   for(i=0;i < PIXEL_PER_THREAD;i++) {
      p2[i+2*PIXEL_PER_THREAD*NUM_THREAD_PER_CORE]=red[i]+p1[2*i];

      p2[i+PIXEL_PER_THREAD*NUM_THREAD_PER_CORE]=green[i]+p1[2*i];

      p2[i]=blue[i]+p1[2*i];   
   }
}

// Write adjacent R,G,B triples for the two pixels.

_kernel_ void yuyv2rgb::final_rgb_interleave() {
   int i;
   for(i=0;i < PIXEL_PER_THREAD;i++)
   {
      p2[RGB_PIXEL_SIZE*i+2] = blue[i]+p1[2*i];

      p2[RGB_PIXEL_SIZE*i+1]=green[i]+p1[2*i];

      p2[RGB_PIXEL_SIZE*i]=red[i]+p1[2*i];   
   }
}

// Write separate R, G and B planes.

_kernel_ void yuyv2rgb::final_rgb_split() {
   int i;
   for(i=0;i < PIXEL_PER_THREAD;i++) {
      p2[i+2*PIXEL_PER_THREAD*NUM_THREAD_PER_CORE]=blue[i]+p1[2*i];

      p2[i+PIXEL_PER_THREAD*NUM_THREAD_PER_CORE]=green[i]+p1[2*i];

      p2[i]=red[i]+p1[2*i];   
   }
}

// Copy workers. Each thread handles one pixel per lane. The in/out
// initializers set p1/p2 independently. Interleaved components start
// at 3*tid with unit spacing. Split components start at tid with a
// spacing of NUM_THREAD_PER_CORE. Single-channel data uses plane zero.

_share vint16 copy::in[RGB_PIXEL_SIZE*NUM_THREAD_PER_CORE];
_share vint16 copy::out[RGB_PIXEL_SIZE*NUM_THREAD_PER_CORE];
vint16 *copy::p1;
vint16 *copy::p2;
vint32 copy::_A;

// RGB2MONO rounds a Q9 weighted sum. Pass channels in R,G,B order.
#define RGB2MONO(r,g,b,m) {_A=(r)*154;_A+=(g)*302;_A+=(b)*56;_A+=256;m=_A>>9;}

_kernel_ void copy::in_interleave_init() {
   int i;
   i=tid*3;
   p1=&in[i];
}

_kernel_ void copy::in_split_init() {
   int i;
   i=tid;
   p1=&in[i];
}

_kernel_ void copy::out_interleave_init() {
   int i;
   i=tid*3;
   p2=&out[i];
}

_kernel_ void copy::out_split_init() {
   int i;
   i=tid;
   p2=&out[i];
}

// The four layout pairs below follow the same naming convention.
// A plain copy keeps channel order. A _reverse worker swaps red and
// blue. RGB/BGR selects the input order for luminance. A _mono suffix
// on a three-channel destination replicates the result across channels.
_kernel_ void copy::interleave2split() {
   p2[0]=p1[0];
   p2[NUM_THREAD_PER_CORE]=p1[1];
   p2[2*NUM_THREAD_PER_CORE]=p1[2];
}

_kernel_ void copy::interleaveRGB2split_mono() {
   vint16 mono;
   RGB2MONO(p1[0],p1[1],p1[2],mono);
   p2[0]=mono;
   p2[NUM_THREAD_PER_CORE]=mono;
   p2[2*NUM_THREAD_PER_CORE]=mono;
}

_kernel_ void copy::interleaveBGR2split_mono() {
   vint16 mono;
   RGB2MONO(p1[2],p1[1],p1[0],mono);
   p2[0]=mono;
   p2[NUM_THREAD_PER_CORE]=mono;
   p2[2*NUM_THREAD_PER_CORE]=mono;
}

_kernel_ void copy::interleave2split_reverse() {
   p2[0]=p1[2];
   p2[NUM_THREAD_PER_CORE]=p1[1];
   p2[2*NUM_THREAD_PER_CORE]=p1[0];
}

// Gather a pixel from three planes into one adjacent triple.
_kernel_ void copy::split2interleave() {
   p2[0]=p1[0];
   p2[1]=p1[NUM_THREAD_PER_CORE];
   p2[2]=p1[2*NUM_THREAD_PER_CORE];
}

_kernel_ void copy::splitRGB2interleave_mono() {
   vint16 mono;
   RGB2MONO(p1[0],p1[NUM_THREAD_PER_CORE],p1[2*NUM_THREAD_PER_CORE],mono);
   p2[0]=mono;
   p2[1]=mono;
   p2[2]=mono;
}

_kernel_ void copy::splitBGR2interleave_mono() {
   vint16 mono;
   RGB2MONO(p1[2*NUM_THREAD_PER_CORE],p1[NUM_THREAD_PER_CORE],p1[0],mono);
   p2[0]=mono;
   p2[1]=mono;
   p2[2]=mono;
}

_kernel_ void copy::split2interleave_reverse() {
   p2[0]=p1[2*NUM_THREAD_PER_CORE];
   p2[1]=p1[NUM_THREAD_PER_CORE];
   p2[2]=p1[0];
}

// Read and write three planes at the same spatial position.
_kernel_ void copy::split2split() {
   p2[0]=p1[0];
   p2[NUM_THREAD_PER_CORE]=p1[NUM_THREAD_PER_CORE];
   p2[2*NUM_THREAD_PER_CORE]=p1[2*NUM_THREAD_PER_CORE];
}

_kernel_ void copy::splitRGB2split_mono() {
   vint16 mono;

   RGB2MONO(p1[0],p1[NUM_THREAD_PER_CORE],p1[2*NUM_THREAD_PER_CORE],mono);
   p2[0]=mono;
   p2[NUM_THREAD_PER_CORE]=mono;
   p2[2*NUM_THREAD_PER_CORE]=mono;
}

_kernel_ void copy::splitBGR2split_mono() {
   vint16 mono;

   RGB2MONO(p1[2*NUM_THREAD_PER_CORE],p1[NUM_THREAD_PER_CORE],p1[0],mono);
   p2[0]=mono;
   p2[NUM_THREAD_PER_CORE]=mono;
   p2[2*NUM_THREAD_PER_CORE]=mono;
}

_kernel_ void copy::split2split_reverse() {
   p2[0]=p1[2*NUM_THREAD_PER_CORE];
   p2[NUM_THREAD_PER_CORE]=p1[NUM_THREAD_PER_CORE];
   p2[2*NUM_THREAD_PER_CORE]=p1[0];
}

// Read and write adjacent triples at the same spatial position.
_kernel_ void copy::interleave2interleave() {
   p2[0]=p1[0];
   p2[1]=p1[1];
   p2[2]=p1[2];
}

_kernel_ void copy::interleaveRGB2interleave_mono() {
   vint16 mono;
   RGB2MONO(p1[0],p1[1],p1[2],mono);
   p2[0]=mono;
   p2[1]=mono;
   p2[2]=mono;
}

_kernel_ void copy::interleaveBGR2interleave_mono() {
   vint16 mono;
   RGB2MONO(p1[2],p1[1],p1[0],mono);
   p2[0]=mono;
   p2[1]=mono;
   p2[2]=mono;
}

_kernel_ void copy::interleave2interleave_reverse() {
   p2[0]=p1[2];
   p2[1]=p1[1];
   p2[2]=p1[0];
}

// Expand one grayscale sample into all three interleaved channels.
_kernel_ void copy::split_mono2interleave_mono() {
   p2[0]=p1[0];
   p2[1]=p1[0];
   p2[2]=p1[0];
}

// Copy a single sample unchanged.
_kernel_ void copy::mono2mono() {
   p2[0]=p1[0];
}

// The four 2mono workers write just one luminance value per pixel.
_kernel_ void copy::interleaveRGB2mono() {
   RGB2MONO(p1[0],p1[1],p1[2],p2[0]);
}

_kernel_ void copy::splitRGB2mono() {
   RGB2MONO(p1[0],p1[NUM_THREAD_PER_CORE],p1[2*NUM_THREAD_PER_CORE],p2[0]);
}

_kernel_ void copy::interleaveBGR2mono() {
   RGB2MONO(p1[2],p1[1],p1[0],p2[0]);
}

_kernel_ void copy::splitBGR2mono() {
   RGB2MONO(p1[2*NUM_THREAD_PER_CORE],p1[NUM_THREAD_PER_CORE],p1[0],p2[0]);
}



