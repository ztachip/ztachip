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
 * @file of_ref.c
 * @brief CPU counterpart of kernel_of_exe in ../kernels/of.m.
 * See ../kernels/of.p for the gradient and flow stages.
 * See of_ref.h for buffers and arguments.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../base/zta.h"
#include "../kernels/of.h"
#include "of_ref.h"

// Arithmetic right shift, including negative operands. C leaves a signed
// right shift of a negative value implementation-defined.
static inline int floor_shift(int v,int bits) {
   return v < 0 ? -1-((-1-v)>>bits) : v>>bits;
}

// Interpret the low bits exactly as a signed hardware register.
static inline int signed_bits(int v,int bits) {
   unsigned int sign=1u<<(bits-1);
   return (int)(((unsigned int)v & (2*sign-1))^sign)-(int)sign;
}

// stream.vhd saturates to a signed 12-bit input before lookup.
static inline int limit_spu(int v) {
   const int half=1<<(SPU_DATA_WIDTH-1);
   return v < -half ? -half : (v >= half ? half-1 : v);
}

// The top seven bits select a (slope,base) pair. The low five bits
// interpolate within it. The SPU rounds the product before adding the base.
static inline int remap(const int16_t *table,int v) {
   unsigned int code=(unsigned int)limit_spu(v) & ((1u<<SPU_DATA_WIDTH)-1);
   const int16_t *pair=table+2*(code>>SPU_REMAINDER_LN);
   int fraction=(int)(code & (SPU_REMAINDER-1));
   int slope=signed_bits(pair[0],SPU_DATA_WIDTH);
   int delta=floor_shift(slope*fraction+SPU_REMAINDER/2,SPU_REMAINDER_LN);
   return signed_bits(pair[1]+delta,SPU_DATA_WIDTH);
}

// Match the callbacks in of.cpp. The reciprocal callback converts to
// integer before round(), so division truncates toward zero here too.
static int callback(int stream,int v) {
   if(stream==0)
      return limit_spu(32768/(v==0 ? 1 : v));
   if(stream==2 || (stream==3 && v < 0))
      v=-v;
   return v < 0 ? 0 : (v > 255 ? 255 : v);
}

// Build the same piecewise-linear tables as ztaBuildSpuBundle. Calling
// 32768/det directly for each pixel would change the saved flow vectors.
static void build_tables(int16_t *tables,int count) {
   for(int stream=0;stream < count;stream++) {
      for(int i=0;i < SPU_SIZE;i++) {
         int first=signed_bits(i*SPU_REMAINDER,SPU_DATA_WIDTH);
         int a=callback(stream,first);
         int b=callback(stream,first+SPU_REMAINDER-1);
         *tables++=(int16_t)((b-a)*SPU_REMAINDER/(SPU_REMAINDER-1));
         *tables++=(int16_t)a;
      }
   }
}

// See of::calc_gradient in ../kernels/of.p.
static void gradients(const uint8_t *curr,const uint8_t *prev,int srcStride,
                      int w,int h,int16_t *gx,int16_t *gy,int16_t *gt,int dstStride) {
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         int dx=0,dy=0,dt=0;
         for(int j=-TILE_MAX_PAD;j <= TILE_MAX_PAD;j++) {
            if(y+j < 0 || y+j >= h)
               continue;
            for(int k=-TILE_MAX_PAD;k <= TILE_MAX_PAD;k++) {
               if(x+k < 0 || x+k >= w)
                  continue;
               size_t i=(size_t)(y+j)*srcStride+(x+k);
               int v=curr[i];
               dx+=k*(j==0 ? 2 : 1)*v;
               dy+=j*(k==0 ? 2 : 1)*v;
               dt+=v-prev[i];
            }
         }
         size_t i=(size_t)y*dstStride+x;
         gx[i]=(int16_t)dx;
         gy[i]=(int16_t)dy;
         gt[i]=(int16_t)dt;
      }
   }
}

// See of1::calc_lucus_kanade and calc_lucus_kanade_final in ../kernels/of.p.
static void flow(const int16_t *gx,const int16_t *gy,const int16_t *gt,int stride,
                 int w,int h,int16_t *vx,int16_t *vy,uint8_t *display,const int16_t *tables) {
   const size_t plane=(size_t)w*h;
   const int pad=OF1_TILE_MAX_PAD;
   for(int y=0;y < h;y++) {
      for(int x=0;x < w;x++) {
         int xx=0,yy=0,xy=0,xt=0,yt=0;
         for(int j=y-pad;j <= y+pad;j++) {
            if(j < 0 || j >= h)
               continue;
            for(int k=x-pad;k <= x+pad;k++) {
               if(k < 0 || k >= w)
                  continue;
               size_t i=(size_t)j*stride+k;
               xx+=gx[i]*gx[i];
               yy+=gy[i]*gy[i];
               xy+=gx[i]*gy[i];
               xt+=gx[i]*gt[i];
               yt+=gy[i]*gt[i];
            }
         }
         xx>>=16;
         yy>>=16;
         xy=floor_shift(xy,16);
         xt=floor_shift(xt,16);
         yt=floor_shift(yt,16);

         // Match the 16-bit intermediate stores before REMAP(0).
         int det=signed_bits(floor_shift(xx*yy-xy*xy,1),16);
         int nx=signed_bits(floor_shift(yy*xt+xy*yt,2),16);
         int ny=signed_bits(floor_shift(xy*xt-xx*yt,2),16);
         int reciprocal=det==0 ? 0 : remap(tables,det);
         size_t i=(size_t)y*w+x;
         vx[i]=(int16_t)signed_bits(floor_shift(nx*reciprocal,10),16);
         vy[i]=(int16_t)signed_bits(floor_shift(ny*reciprocal,10),16);
         if(display) {
            display[i]=(uint8_t)remap(tables+SPU_LOOKUP_SIZE,vx[i]);
            display[plane+i]=(uint8_t)remap(tables+2*SPU_LOOKUP_SIZE,vx[i]);
            display[2*plane+i]=(uint8_t)remap(tables+3*SPU_LOOKUP_SIZE,vy[i]);
         }
      }
   }
}

void kernel_ref_of_exe(
   unsigned int req_id,
   unsigned int _input[2],
   unsigned int _x_gradient,
   unsigned int _y_gradient,
   unsigned int _t_gradient,
   unsigned int _x_vect,
   unsigned int _y_vect,
   unsigned int _display,
   unsigned int _spu,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h) {
   const uint8_t *curr=(const uint8_t *)(uintptr_t)_input[0];
   const uint8_t *prev=(const uint8_t *)(uintptr_t)_input[1];
   int16_t *gx=(int16_t *)(uintptr_t)_x_gradient;
   int16_t *gy=(int16_t *)(uintptr_t)_y_gradient;
   int16_t *gt=(int16_t *)(uintptr_t)_t_gradient;
   int16_t *vx=(int16_t *)(uintptr_t)_x_vect;
   int16_t *vy=(int16_t *)(uintptr_t)_y_vect;
   uint8_t *display=(uint8_t *)(uintptr_t)_display;
   const int16_t *bundle=(const int16_t *)(uintptr_t)_spu;
   int16_t defaults[4*SPU_LOOKUP_SIZE];
   const int count=display ? 4 : 1;
   (void)req_id;
   assert(_w > 0 && _h > 0);
   assert(_x_off >= 0 && _x_off <= _src_w-_w);
   assert(_y_off >= 0 && _y_off <= _src_h-_h);
   assert(_dst_w >= _w && _dst_h >= _h);
   (void)_src_h;
   (void)_dst_h;
   assert(!bundle || bundle[0] >= count);

   // Skip the bundle's table count when using a caller-provided bundle.
   if(!bundle)
      build_tables(defaults,count);
   size_t origin=(size_t)_y_off*_src_w+_x_off;
   gradients(curr+origin,prev+origin,_src_w,_w,_h,gx,gy,gt,_dst_w);
   flow(gx,gy,gt,_dst_w,_w,_h,vx,vy,display,bundle ? bundle+1 : defaults);
}
