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
#include "fcn.h"

// Fully connected. Each thread keeps a private weight vector per
// input and a running sum per output lane. The input chunk is shared
// by all threads on this PCORE. See innerProduct in fcn.m for packing.

_share int16 inner_product::bot[IP_CHUNK_SIZE];
vint16 inner_product::coef[IP_CHUNK_SIZE];
vint16 inner_product::top;
int inner_product::out_scale;
vint32 inner_product::_A;
vint16 inner_product::biasHi;
vint16 inner_product::biasLo;

// Cache the final right shift for all batches on this HART.
_kernel_ void inner_product::init(int _out_scale) {
   out_scale=_out_scale;
}

// Reconstruct the signed bias once per batch, before any partial sums.
_kernel_ void inner_product::start() {
   _A = biasHi;
   _A = (_A << (DATA_BIT_WIDTH-2));
   _A += biasLo;
}

// Accumulate eight scalar inputs against eight vectors of weights.
_kernel_ void inner_product::exe() {
   int i;
#pragma unroll
   for(i=0;i < IP_CHUNK_SIZE;i++) {
      _A += bot[i]*coef[i];
   }
}

// Shift into the transfer register. The SPU applies the activation.

_kernel_ void inner_product::activate_none() {
   top = _A >> out_scale;
}

// The max_pool workers implement global average pooling.

vint16 max_pool::bot[POOL_BOT_SIZE];
vint32 max_pool::_A;
int max_pool::out_scale;
vint16 max_pool::top;

// Initialize the per-lane channel sums and remember the output shift.
_kernel_ void max_pool::init(int _out_scale) {
   out_scale=_out_scale;
   _A=0;
}

// Accumulate POOL_BOT_SIZE pixels per channel. Each lane retains its
// sum across all chunks of the plane, including the padded final chunk.
 
_kernel_ void max_pool::exe() {
   vint16 *p;
   int i;
   p=bot;
#pragma unroll
   for(i=0;i < POOL_BOT_SIZE;i++) {
      _A += p[0];
      p++;
   }
}

// Pass the scaled sum to the SPU and clear the next batch's accumulators.
_kernel_ void max_pool::finish() {
   top = _A >> out_scale;
   _A = 0;
}

// Shared staging area for kernel_concatenate_exe and kernel_logistic_exe.

_share int16 concatenate::buf[CONCATENATE_BUFSZ];

// dummy references the buffer so the PCORE image exposes it to fcn.m.
// Neither transfer path launches this function.

_kernel_ void concatenate::dummy(int16 _dummy) {
   buf[0]=_dummy;
}
