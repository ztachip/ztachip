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

// Pixel filters for resize.m. The box workers apply one fixed Q8 kernel
// per thread across independent lanes. The generic worker sees a single
// plane. The RGB worker uses the same weights for all three components
// of a cropped interleaved row. Its skip is a byte distance from the
// aligned read address. It need not fall on a pixel boundary.
//
// Keep the order of the two one-dimensional passes. Truncate and remap
// the horizontal result to bytes before filtering vertically. Combining
// the two sums changes rounding. Compare all three output planes with
// the separate PC color and resize nodes before comparing class scores.
// The bicubic helpers use different coefficients and coordinates.

#include "../../../base/zta.h"
#include "resize.h"

// Bicubic helpers. These are separate from the resize_box workers
// selected by kernel_resize_exe in resize.m.

_share vint16 resize::inbuf[RESIZE_MAX_INBUF];
_share vint16 resize::outbuf[RESIZE_MAX_OUTBUF];
int resize::x;
int resize::y;
vint16 *resize::p_in;
vint16 *resize::p_out;
_share int16 resize::fract0[TILE_DIM];
_share int16 resize::fract1[TILE_DIM];
_share int16 resize::fract2[TILE_DIM];
vint32 resize::_A;
vint32 resize::_B;
_share int16 resize::pixel[8];

// Decode x from bits 0..2 and y from bits 3..5 of each coordinate.
// _pixel addresses the padded input. _pixel2 selects the output and
// the indices into the fractional coefficient tables.

_kernel_ void resize::init(int _pixel,int _pixel2) {
   int i;
   x=(_pixel)&7;
   y=(_pixel>>3)&7;
   i=y*(TILE_DIM+TILE_PAD)+x;
   p_in=&inbuf[i];

   x=(_pixel2)&7; // x coordinate of output pixel within the tile
   y=(_pixel2>>3)&7; // y coordinate of output pixel within the tile
   i=y*TILE_DIM+x; // Position to output pixel
   p_out=&outbuf[i]; // Pointer to output pixel
}

// HERMITE interpolates four samples using three fixed-point coefficients.

#define HERMITE(X,OUT,IN) { _B=-IN[0]; \
                            _B=_B+3*IN[1]; \
                            _B=_B-3*IN[2]; \
                            OUT=_B+IN[3]; \
                            _A=OUT*fract2[X]; \
                            _B=2*IN[0]; \
                            _B=_B-5*IN[1]; \
                            _B=_B+4*IN[2]; \
                             OUT=_B-IN[3]; \
                            _A+=OUT*fract1[X]; \
                             OUT=(IN[2]-IN[0]); \
                            _A+=OUT*fract0[X]; \
                            _A=_A >> 3; \
                            _A=_A >> 3; \
                            OUT=_A >> 2; \
                            OUT+=IN[1];}
// Interpolate four rows horizontally, then interpolate their four
// results vertically. Each lane processes the same position in its tile.
_kernel_ void resize::exe() {
   vint16 c[4];
   HERMITE(x,c[0],p_in);
   p_in+=TILE_DIM+TILE_PAD;
   HERMITE(x,c[1],p_in);
   p_in+=TILE_DIM+TILE_PAD;
   HERMITE(x,c[2],p_in);
   p_in+=TILE_DIM+TILE_PAD;
   HERMITE(x,c[3],p_in);
   HERMITE(y,p_out[0],c);
}

// Box filter used by resize.m. A vector spans independent rows in the
// horizontal pass and independent columns in the vertical pass.

_share vint16 resize_box::inbuf[BOX_RESIZE_MAX_INBUF];
_share vint16 resize_box::outbuf[BOX_RESIZE_MAX_OUTBUF];
vint16 *resize_box::p_in;
vint16 *resize_box::p_out;
vint32 resize_box::_A;
int16 resize_box::filter[BOX_RESIZE_MAX_FILTER];
int resize_box::scale;

// Each thread starts at its own source offset filteri and writes slot
// tid. Its private weights apply to all vector lanes and all tiles.
_kernel_ void resize_box::init(int filteri) {
   int i;
   i=tid;
   p_out=&outbuf[i];
   p_in=&inbuf[filteri];
   scale=BOX_RESIZE_SCALE;
}

// exe3..exe8 specialize the dot product to the selected tap count.
// Unrolling keeps the sample offsets constant. Drop eight fractional
// bits before the SPU normalizes the sum on the transfer to DDR.

_kernel_ void resize_box::exe3() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 3;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}

_kernel_ void resize_box::exe4() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 4;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}

_kernel_ void resize_box::exe5() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 5;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}

_kernel_ void resize_box::exe6() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 6;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}

_kernel_ void resize_box::exe7() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 7;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}

_kernel_ void resize_box::exe8() {
   int i;
   _A = p_in[0]*filter[0];
#pragma unroll
   for(i=1;i < 8;i++) {
      _A += p_in[i]*filter[i];
   }
   _A=_A>>scale;
   p_out[0]=_A;
}


// Three channels share one set of box weights. A lane follows a
// source row and a thread makes one x coordinate in all three planes.
// Load a whole aligned RGB strip into shared vectors. "skip" counts
// prefix BYTES, so a DMA boundary inside a pixel is legal. Precompute
// the byte offset for each thread once, then advance by 3 per tap.
// Preserve the original shift BEFORE REMAP(0). Combining the two Q8
// axes into one 2-D division changes the rounding of real images.
_share vint16 resize_rgb::inbuf[BOX_RGB_BYTES];
_share vint16 resize_rgb::outbuf[48];
int16 resize_rgb::filter[BOX_RESIZE_MAX_FILTER];
int resize_rgb::first;
int resize_rgb::scale;
vint16 *resize_rgb::dst;
vint32 resize_rgb::sum;

_kernel_ void resize_rgb::init(int filteri) {
   int i;
   i=tid;
   first=filteri*3;
   dst=&outbuf[i];
   scale=BOX_RESIZE_SCALE;
}

_kernel_ void resize_rgb::exe3(int skip) {
   int c,pos;
   vint16 *p;
   vint16 *q;
   q=dst;
   pos=skip;
   pos+=first;
   p=&inbuf[pos];
#pragma unroll
   for(c=0;c<3;c++) {
      sum=p[0]*filter[0];
      sum+=p[3]*filter[1];
      sum+=p[6]*filter[2];
      sum=sum>>scale;
      q[0]=sum;
      q+=16;
      p+=1;
   }
}
