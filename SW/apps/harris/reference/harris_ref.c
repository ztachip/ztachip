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
 * @file harris_ref.c
 * @brief CPU counterpart of kernel_harris_exe in ../kernels/harris.m.
 * See ../kernels/harris.p for the three Harris stages.
 * See harris_ref.h for buffers and arguments.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../kernels/harris.h"
#include "harris_ref.h"

// Equivalent to ((v >> 10) + 1) >> 1 in harris1::calc. Shifting
// nonnegative operands makes the result portable for negative cross terms.
static inline int round_q11(int v) {
   v+=1024;
   return v < 0 ? -1-((-1-v)>>11) : v>>11;
}

// See harris::calc_gradient in ../kernels/harris.p.
static void gradients(const uint8_t *src,int stride,int w,int h,
                      int16_t *gx,int16_t *gy,int dstStride) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         int dx=0,dy=0;
         for(int j=-TILE_MAX_PAD;j <= TILE_MAX_PAD;j++) {
            if(y+j < 0 || y+j >= h)
               continue;
            const uint8_t *row=src+(size_t)(y+j)*stride;
            int left=x > 0 ? row[x-1] : 0;
            int right=x+1 < w ? row[x+1] : 0;
            dx+=(j==0 ? 2 : 1)*(right-left);
            dy+=j*(left+2*row[x]+right);
         }
         size_t i=(size_t)y*dstStride+x;
         gx[i]=(int16_t)dx;
         gy[i]=(int16_t)dy;
      }
   }
}

// See harris1::calc in ../kernels/harris.p for the rounding order.
static void scores(const int16_t *gx,const int16_t *gy,int stride,
                   int w,int h,int16_t *score) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         int xx=0,yy=0,xy=0;
         for(int j=y-1;j <= y+1;j++) {
            if(j < 0 || j >= h)
               continue;
            for(int k=x-1;k <= x+1;k++) {
               if(k < 0 || k >= w)
                  continue;
               size_t i=(size_t)j*stride+k;
               xx+=gx[i]*gx[i];
               yy+=gy[i]*gy[i];
               xy+=gx[i]*gy[i];
            }
         }
         xx=round_q11(xx);
         yy=round_q11(yy);
         xy=round_q11(xy);
         int trace=xx+yy;
         int det=xx*yy-xy*xy;
         int response=-round_q11(((trace*trace)>>4)-det);
         score[(size_t)y*w+x]=(int16_t)(response > 0 ? response : 0);
      }
   }
}

// See harris2::calc in ../kernels/harris.p for the tie rule.
static void suppress(const int16_t *score,int w,int h,int16_t *output) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         size_t i=(size_t)y*w+x;
         int16_t v=score[i];
         for(int j=y-1;j <= y+1 && v;j++) {
            if(j < 0 || j >= h)
               continue;
            for(int k=x-1;k <= x+1;k++) {
               if(k >= 0 && k < w && score[(size_t)j*w+k] > v) {
                  v=0;
                  break;
               }
            }
         }
         output[i]=v;
      }
   }
}

void kernel_ref_harris_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _x_gradient,
   unsigned int _y_gradient,
   unsigned int _score,
   unsigned int _output,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   int16_t *gx=(int16_t *)(uintptr_t)_x_gradient;
   int16_t *gy=(int16_t *)(uintptr_t)_y_gradient;
   int16_t *score=(int16_t *)(uintptr_t)_score;
   int16_t *output=(int16_t *)(uintptr_t)_output;
   (void)_req_id;
   assert(_w > 0 && _h > 0);
   assert(_x_off >= 0 && _x_off <= _src_w-_w);
   assert(_y_off >= 0 && _y_off <= _src_h-_h);
   assert(_dst_w >= _w && _dst_h >= _h);
   (void)_src_h;
   (void)_dst_h;

   gradients(input+(size_t)_y_off*_src_w+_x_off,_src_w,_w,_h,gx,gy,_dst_w);
   scores(gx,gy,_dst_w,_w,_h,score);
   suppress(score,_w,_h,output);
}
