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
 * @file canny_ref.c
 * @brief CPU counterpart of kernel_canny_exe in ../kernels/canny.m.
 * See ../kernels/canny.p for the pixel operators and canny_ref.h for
 * buffer sizes. The intermediate images can be compared after each pass.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

// Share the direction codes with the original kernel in both builds.
#include "../kernels/canny.h"

// Keep the original source pitch after moving to the cropped origin.
static inline int pixel(const uint8_t *src,int stride,int w,int h,int x,int y) {
   if(x < 0 || x >= w || y < 0 || y >= h)
      return 0;
   return src[(size_t)y*stride+x];
}

// Apply the same zero border to the magnitude and suppressed-maxima images.
static inline int value(const int16_t *src,int stride,int w,int h,int x,int y) {
   if(x < 0 || x >= w || y < 0 || y >= h)
      return 0;
   return src[(size_t)y*stride+x];
}

// See canny::calc_gradient in ../kernels/canny.p.
static void canny_phase_0(const uint8_t *src,int src_w,int w,int h,
                          int16_t *magnitude,uint8_t *phase,int dst_w) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         int nw=pixel(src,src_w,w,h,x-1,y-1);
         int n =pixel(src,src_w,w,h,x,  y-1);
         int ne=pixel(src,src_w,w,h,x+1,y-1);
         int l =pixel(src,src_w,w,h,x-1,y);
         int r =pixel(src,src_w,w,h,x+1,y);
         int sw=pixel(src,src_w,w,h,x-1,y+1);
         int s =pixel(src,src_w,w,h,x,  y+1);
         int se=pixel(src,src_w,w,h,x+1,y+1);

         // Each signed gradient is in [-1020,1020] for unsigned 8-bit input.
         // Keep gx*gy in 32-bit arithmetic to preserve its sign.
         int gx=(ne+2*r+se)-(nw+2*l+sw);
         int gy=(sw+2*s+se)-(nw+2*n+ne);
         int ax=abs(gx);
         int ay=abs(gy);
         size_t i=(size_t)y*dst_w+x;
         magnitude[i]=(int16_t)((ax > ay) ? ax+(ay>>1) : ay+(ax>>1));

         if(8*ay > 19*ax)
            phase[i]=DIRECTION_NS;
         else if(8*ay < 3*ax)
            phase[i]=DIRECTION_EW;
         else
            phase[i]=(gx*gy >= 0) ? DIRECTION_NE_SW : DIRECTION_NW_SE;
      }
   }
}

// See canny1::calc_maxima in ../kernels/canny.p.
static void canny_phase_1(const int16_t *magnitude,const uint8_t *phase,
                          int stride,int w,int h,int16_t *maxima) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         size_t i=(size_t)y*stride+x;
         int v=magnitude[i];
         int dx=1,dy=0;
         // Use the neighbor offsets selected by the phase code in calc_maxima.
         switch(phase[i]) {
            case DIRECTION_EW:                         break;
            case DIRECTION_NS:    dx=0; dy=1;          break;
            case DIRECTION_NE_SW: dy=1;  /* NW, SE */  break;
            case DIRECTION_NW_SE: dy=-1; /* SW, NE */  break;
         }
         int a=value(magnitude,stride,w,h,x-dx,y-dy);
         int b=value(magnitude,stride,w,h,x+dx,y+dy);
         maxima[(size_t)y*w+x]=(int16_t)((v > a && v > b) ? v : 0);
      }
   }
}

// See canny2::threshold_hysteris in ../kernels/canny.p.
static void canny_phase_2(const int16_t *maxima,uint8_t *output,int w,int h,
                          int16_t lo,int16_t hi) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         size_t i=(size_t)y*w+x;
         int v=maxima[i];
         int edge=(v >= hi);
         if(!edge && v >= lo) {
            // The center is below hi, so scanning the whole window gives
            // the same result as testing only its eight neighbors.
            for(int dy=-1;dy <= 1 && !edge;dy++) {
               for(int dx=-1;dx <= 1;dx++) {
                  if(value(maxima,w,w,h,x+dx,y+dy) >= hi) {
                     edge=1;
                     break;
                  }
               }
            }
         }
         output[i]=edge ? 255 : 0;
      }
   }
}

// Keep C linkage when the PC project compiles this file as C++.
#ifdef __cplusplus
extern "C"
#endif
void kernel_ref_canny_exe(
   unsigned int req_id,
   unsigned int _input,
   unsigned int _magnitude,
   unsigned int _phase,
   unsigned int _maxima,
   unsigned int _output,
   int _threshold_lo,
   int _threshold_hi,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h) {
   // Convert the original kernel's 32-bit addresses to typed pointers once.
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   int16_t *magnitude=(int16_t *)(uintptr_t)_magnitude;
   uint8_t *phase=(uint8_t *)(uintptr_t)_phase;
   int16_t *maxima=(int16_t *)(uintptr_t)_maxima;
   uint8_t *output=(uint8_t *)(uintptr_t)_output;

   (void)req_id;
   assert(_w > 0 && _h > 0);
   assert(_x_off >= 0 && _x_off <= _src_w-_w);
   assert(_y_off >= 0 && _y_off <= _src_h-_h);
   assert(_dst_w >= _w && _dst_h >= _h);
   (void)_src_h;
   (void)_dst_h;

   // Only the source is offset. Every result starts at its buffer origin.
   canny_phase_0(input+(size_t)_y_off*_src_w+_x_off,_src_w,_w,_h,magnitude,phase,_dst_w);
   canny_phase_1(magnitude,phase,_dst_w,_w,_h,maxima);
   canny_phase_2(maxima,output,_w,_h,(int16_t)_threshold_lo,(int16_t)_threshold_hi);
}
