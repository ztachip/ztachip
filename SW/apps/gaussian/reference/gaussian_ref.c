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

/**
 * @file gaussian_ref.c
 * @brief CPU counterpart of kernel_gaussian_exe in ../kernels/gaussian.m.
 * See ../kernels/gaussian.p for iconv::exe_7x7.
 * See gaussian_ref.h for buffers and arguments.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../kernels/gaussian.h"
#include "gaussian_ref.h"

void kernel_ref_gaussian_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _kernel,
   int _nchannel,
   int _ksz,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h
) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   uint8_t *output=(uint8_t *)(uintptr_t)_output;
   const int16_t *kernel=(const int16_t *)(uintptr_t)_kernel;
   const int pad=_ksz/2;
   (void)_req_id;
   assert(_ksz > 0 && _ksz <= TILE_MAX_KZ && (_ksz & 1));
   assert(_w > 0 && _h > 0);
   assert(_x_off >= 0 && _x_off <= _src_w-_w);
   assert(_y_off >= 0 && _y_off <= _src_h-_h);
   assert(_dst_w >= _w && _dst_h >= _h);
   (void)_src_h;
   (void)_dst_h;

   for(int ch=0;ch < _nchannel;ch++) {
      const uint8_t *src=input+(size_t)ch*_src_w*_src_h+(size_t)_y_off*_src_w+_x_off;
      uint8_t *dst=output+(size_t)ch*_dst_w*_dst_h;
      for(int y=0;y < _h;y++) {
         for(int x=0;x < _w;x++) {
            int32_t sum=0;
            // Skip zero padding without moving the corresponding weights.
            for(int ky=0;ky < _ksz;ky++) {
               int sy=y+ky-pad;
               if(sy < 0 || sy >= _h)
                  continue;
               const uint8_t *row=src+(size_t)sy*_src_w;
               for(int kx=0;kx < _ksz;kx++) {
                  int sx=x+kx-pad;
                  if(sx >= 0 && sx < _w)
                     sum+=row[sx]*kernel[ky*_ksz+kx];
               }
            }
            // Use an unsigned shift to preserve the low byte for negative sums.
            dst[(size_t)y*_dst_w+x]=(uint8_t)((uint32_t)(sum+(1<<(SCALE_FACTOR-1)))>>SCALE_FACTOR);
         }
      }
   }
}
