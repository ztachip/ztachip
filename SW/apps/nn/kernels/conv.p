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

#include "../../../base/zta.h"
#include "conv.h"

// Regular 3x3. See conv.m for the PCORE groups and DDR layouts.
// Each thread reads scalar pixels from the shared tile. A vector MAC
// combines one pixel with the weights for eight output channels. The
// thread keeps a separate 32-bit vector sum for each assigned output row.

_share vint16 convolution::coef[MAX_SMALL_KERNEL_SIZE];
_share int16 convolution::bot[CONV_SMALL_BOTSZ];
_share vint16 convolution::biasHi;
_share vint16 convolution::biasLo;
vint16 convolution::top[MAX_CONV_Y_DIM];
int16 *convolution::p;
int convolution::out_scale;
int16 convolution::in_scale;
vint32 convolution::_A[MAX_CONV_Y_DIM];
int convolution::dx;

// Rebuild the adjusted bias as signed high * 2^14 + signed low.
// Seed each row once, before MCORE streams the input channels.
_kernel_ void convolution::start(_global int count) {
   int i;
   for(i=0;i < count;i++) {
      _A[i] = biasHi;
      _A[i] = (_A[i] << (DATA_BIT_WIDTH-2));
      _A[i] += biasLo;
   }
}

// mypid is the core index within its group. Stride spaces the
// input windows in both dimensions. _dx is the padded input pitch.
_kernel_ void convolution::init(int stride,int conv_dx_log,int mypid,int _out_scale,int16 _in_scale,int _dx) {
    int i;
    i=mypid*_dx;
    i=i*stride+tid*stride;
    p=&bot[i];
    out_scale=_out_scale;
    in_scale=_in_scale;
    dx=_dx;
}

// Accumulate one input channel into row k. offset selects the row
// block, and dx advances between the three rows of the window.
_kernel_ void convolution::exe3x3(_global int k,_global int offset) {
   int i,j;
   int16 *p2;

#pragma unroll
   for(j=0;j < 3;j++) {
      _A[k] += p[offset+j]*coef[j];
   }
   p2 = p+dx;
#pragma unroll
   for(i=1;i < 2;i++) {
#pragma unroll
      for(j=0;j < 3;j++) {
         _A[k] += p2[offset+j]*coef[i*3+j];
      }
      p2 += dx;
   }
#pragma unroll
   for(j=0;j < 3;j++) {
      _A[k] += p2[offset+j]*coef[2*3+j];
   }
}

// Shift the completed sum into a 16-bit register for SPU table 0.
_kernel_ void convolution::activate(_global int idx) {
   top[idx] = _A[idx] >> out_scale;
}

// Depthwise 3x3. Pixels and coefficients are both vectors. Each lane
// sums nine products for one channel, with no cross-channel reduction.

_share vint16 convolution_depthwise::coef[MAX_DEPTHWISE_KERNEL_SIZE];
_share vint16 convolution_depthwise::bot[CONV_DEPTHWISE_BOTSZ];
_share vint16 convolution_depthwise::biasHi;
_share vint16 convolution_depthwise::biasLo;
vint16 convolution_depthwise::top[CONV_DEPTHWISE_Y_DIM];
vint16 *convolution_depthwise::p;
int convolution_depthwise::out_scale;
int16 convolution_depthwise::in_scale;
vint32 convolution_depthwise::_A[CONV_DEPTHWISE_Y_DIM];
int convolution_depthwise::dx;

// One output row per core. Thread tid selects the column.
_kernel_ void convolution_depthwise::init(int stride,int mypid,int _out_scale,int16 _in_scale,int _dx) {
   int i;
   i=mypid*_dx;
   i=i*stride+tid*stride;
   p=&bot[i];
   out_scale=_out_scale;
   in_scale=_in_scale;
   dx=_dx;
}

// Two rows per core. The low three tid bits pick a column and the
// high bit picks the row, using the second half of the thread slots.
_kernel_ void convolution_depthwise::init2(int stride,int mypid,int _out_scale,int16 _in_scale,int _dx) {
   int i,j;
   i=(tid>>3);
   j=(tid&7);
   i=j*stride+i*_dx*stride+mypid*_dx*2*stride;
   p=&bot[i];
   out_scale=_out_scale;
   in_scale=_in_scale;
   dx=_dx;
}

// One window completes the output, so seed, accumulate and shift in
// the same call. k selects a result slot and offset moves the window.
_kernel_ void convolution_depthwise::exe3x3(_global int k,_global int offset) {
   int i,j;
   vint16 *p2;

   _A[k] = biasHi;
   _A[k] = (_A[k] << (DATA_BIT_WIDTH-2));
   _A[k] += biasLo;
#pragma unroll
   for(j=0;j < 3;j++) {
      _A[k] += p[offset+j]*coef[j];
   }
   p2 = p+dx;
#pragma unroll
   for(i=1;i < 2;i++) {
#pragma unroll
      for(j=0;j < 3;j++) {
         _A[k] += p2[offset+j]*coef[i*3+j];
      }
      p2 += dx;
   }
#pragma unroll
   for(j=0;j < 3;j++) {
      _A[k] += p2[offset+j]*coef[2*3+j];
   }
   top[k] = _A[k] >> out_scale;
}

// Pointwise 1x1. The shared input is flat. A thread processes up to
// eight spatial positions with the same vector of output weights.
_share vint16 convolution1x1::coef[4];
_share int16 convolution1x1::bot[CONV_1X1_BOTSZ];
_share vint16 convolution1x1::biasHi;
_share vint16 convolution1x1::biasLo;
_share vint16 convolution1x1::top[CONV_1X1_Y_DIM*NUM_THREAD_PER_CORE];
int16 *convolution1x1::p;
vint16 *convolution1x1::p2;
int convolution1x1::out_scale;
vint32 convolution1x1::_A[CONV_1X1_Y_DIM];
int convolution1x1::dysz;

// Seed only the active spatial positions with the split bias.
_kernel_ void convolution1x1::start(_global int count) {
   int i;
   for(i=0;i < count;i++) {
      _A[i] = biasHi;
      _A[i] = (_A[i] << (DATA_BIT_WIDTH-2));
      _A[i] += biasLo;
   }
}

// Start at this core's slice. Consecutive accumulators read positions
// dysz apart while adjacent threads read consecutive pixels.
_kernel_ void convolution1x1::init(int mypid,int _out_scale,int _dysz,int _conv_dx) {
   int i;
   i=mypid*_conv_dx+tid;
   p=&bot[i];
   out_scale=_out_scale;
   dysz=_dysz;
   i=tid;
   p2=&top[i];
}

// exe and exe2..exe8 unroll one to eight updates, avoiding a loop and
// unused work in the last block. For each active k the operation is
// _A[k] += p[idx + k*dysz] * coef[idx2]. For paired input planes,
// (idx,idx2) is (0,0) for the first and (plane size,1) for the second.

_kernel_ void convolution1x1::exe8(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[3] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[4] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[5] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[6] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[7] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe7(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[3] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[4] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[5] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[6] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe6(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[3] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[4] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[5] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe5(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[3] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[4] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe4(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[3] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe3(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
   jj = jj+dysz;
   _A[2] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe2(_global int idx,_global int idx2) {
   int jj;
   _A[0] += p[idx]*coef[idx2];
   jj = dysz+idx;
   _A[1] += p[jj]*coef[idx2];
}

_kernel_ void convolution1x1::exe(_global int idx,_global int idx2) {
   _A[0] += p[idx]*coef[idx2];
}

// Store accumulator idx at shared top[tid + idx2] for the DDR gather.
_kernel_ void convolution1x1::activate(_global int idx,_global int idx2) {
   p2[idx2] = _A[idx] >> out_scale;
}

// Add corresponding lanes after the input remaps described in conv.m.

_kernel_ void add::exe(vint16 x1,vint16 x2,vint16 y) {
   y=x1+x2;
}

