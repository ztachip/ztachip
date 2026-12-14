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
 * @file color_ref.c
 * @brief Synchronous CPU counterparts of the entry points in
 * ../kernels/color.m. See ../kernels/color.p for the pixel operators
 * and color_ref.h for the calling conventions.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../base/zta.h"
#include "color_ref.h"

// Compute floor((v + 2^(bits-1)) / 2^bits). Only nonnegative values are
// shifted, so negative chroma contributions round identically on both CPUs.
static inline int round_shift(int v,int bits) {
   v+=1<<(bits-1);
   return (v < 0) ? -1-((-1-v)>>bits) : v>>bits;
}

// Skip the bundle count and interpolate the first SPU table. Its
// 12-bit input selects a 7-bit segment and a 5-bit fraction.
static inline uint8_t map_channel(int value,const int16_t *spu) {
   if(!spu) {
      // Copy has unsigned byte inputs. YUYV uses the UINT8 clamp from
      // GraphNodeColorAndReshape::SpuUInt8Callback when no table is supplied.
      return (uint8_t)(value < 0 ? 0 : (value > 255 ? 255 : value));
   }

   const unsigned int mask=(1u<<SPU_DATA_WIDTH)-1u;
   unsigned int code=(unsigned int)value & mask;
   const int16_t *entry=spu+1+2*(code>>SPU_REMAINDER_LN);
   int fraction=(int)(code & (SPU_REMAINDER-1));
   int slope=(int)((unsigned int)entry[0] & mask);
   if(slope >= (1<<(SPU_DATA_WIDTH-1)))
      slope-=1<<SPU_DATA_WIDTH;

   // Store the low byte of the interpolated result. This also preserves
   // signed INT8 results from SpuInt8Callback in the destination buffer.
   return (uint8_t)(entry[1]+round_shift(slope*fraction,SPU_REMAINDER_LN));
}

// The first channel of pixel i is at byte 3*i for interleaved images and
// byte i otherwise. The next channel is one byte or one image plane away.
static inline void store_pixel(uint8_t *output,size_t i,size_t plane,int fmt,
                               int first,int green,int last,const int16_t *spu) {
   size_t step=(fmt==kChannelFmtInterleave) ? 1 : plane;
   uint8_t *p=output+((fmt==kChannelFmtInterleave) ? RGB_PIXEL_SIZE*i : i);
   p[0]=map_channel(first,spu);
   if(fmt!=kChannelFmtSingle) {
      p[step]=map_channel(green,spu);
      p[2*step]=map_channel(last,spu);
   }
}

// See kernel_copy_exe in ../kernels/color.m and copy workers in color.p.
void kernel_ref_copy_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   int _w,
   int _h,
   int _src_channel_fmt,
   int _src_channel_color,
   int _dst_channel_fmt,
   int _dst_channel_color,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h,
   unsigned int _equalize) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   uint8_t *output=(uint8_t *)(uintptr_t)_output;
   const int16_t *spu=(const int16_t *)(uintptr_t)_equalize;
   const size_t srcPlane=(size_t)_src_w*_src_h;
   const size_t dstPlane=(size_t)_w*_h;
   const size_t step=(_src_channel_fmt==kChannelFmtInterleave) ? 1 : srcPlane;
   (void)_req_id;

   // Use the same full-frame test as copy in ../kernels/color.m.
   int full=(_w==_src_w && _h==_src_h && _w==_dst_w && _h==_dst_h);
   for(int y=0;y < _h;y++) {
      int sy=full ? y : _y_off+y;
      int dy=full ? y : _dst_y+y;
      if(dy < 0 || dy >= _dst_h)
         continue;
      for(int x=0;x < _w;x++) {
         int sx=full ? x : _x_off+x;
         int dx=full ? x : _dst_x+x;
         if(dx < 0 || dx >= _dst_w)
            continue;

         // Pad the source before applying the optional table.
         int first=0,green=0,last=0;
         if(sx >= 0 && sx < _src_w && sy >= 0 && sy < _src_h) {
            size_t i=(size_t)sy*_src_w+sx;
            const uint8_t *p=input+((_src_channel_fmt==kChannelFmtInterleave) ? RGB_PIXEL_SIZE*i : i);
            first=p[0];
            if(_src_channel_fmt==kChannelFmtSingle) {
               green=last=first;
            } else {
               green=p[step];
               last=p[2*step];
            }
         }

         if(_dst_channel_fmt==kChannelFmtSingle ||
            (_dst_channel_color==kChannelColorMono && _src_channel_color!=kChannelColorMono)) {
            // RGB2MONO in color.p uses coefficients that sum to 512.
            int red=(_src_channel_color==kChannelColorRGB) ? first : last;
            int blue=(_src_channel_color==kChannelColorRGB) ? last : first;
            first=green=last=(154*red+302*green+56*blue+256)>>9;
         } else if(_src_channel_color!=_dst_channel_color) {
            int tmp=first;
            first=last;
            last=tmp;
         }
         store_pixel(output,(size_t)dy*_dst_w+dx,dstPlane,_dst_channel_fmt,
                     first,green,last,spu);
      }
   }
}

// See kernel_yuyv2rgb_exe in ../kernels/color.m and yuyv2rgb in color.p.
void kernel_ref_yuyv2rgb_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _spu,
   int _w,
   int _h,
   int _dst_channel_fmt,
   int _dst_channel_color,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h
) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   uint8_t *output=(uint8_t *)(uintptr_t)_output;
   const int16_t *spu=(const int16_t *)(uintptr_t)_spu;
   const size_t plane=(size_t)_w*_h;
   const uint8_t pad[4]={0,0,0,0};
   (void)_req_id;
   (void)_dst_x;
   (void)_dst_y;
   (void)_dst_w;
   (void)_dst_h;

   // The hardware requires the first column to begin a Y0,U,Y1,V pair.
   assert((_x_off & 1)==0 && (_src_w & 1)==0);
   assert(_dst_channel_fmt==kChannelFmtSplit || _dst_channel_fmt==kChannelFmtInterleave);
   assert(_dst_channel_color==kChannelColorRGB || _dst_channel_color==kChannelColorBGR);

   for(int y=0;y < _h;y++) {
      int sy=_y_off+y;
      for(int x=0;x < _w;x+=2) {
         int sx=_x_off+x;
         const uint8_t *p=pad;
         if(sy >= 0 && sy < _src_h && sx >= 0 && sx+1 < _src_w)
            p=input+YUYV_PIXEL_SIZE*((size_t)sy*_src_w+sx);

         // See yuyv2rgb::convert and the final workers in ../kernels/color.p.
         int u=p[1]-128;
         int v=p[3]-128;
         int red=round_shift(583*v,9);
         int green=round_shift(-202*u-297*v,9);
         int blue=round_shift(1040*u,9);
         int first=(_dst_channel_color==kChannelColorRGB) ? red : blue;
         int last=(_dst_channel_color==kChannelColorRGB) ? blue : red;
         for(int j=0;j < 2 && x+j < _w;j++) {
            int luma=p[2*j];
            store_pixel(output,(size_t)y*_w+x+j,plane,_dst_channel_fmt,
                        luma+first,luma+green,luma+last,spu);
         }
      }
   }
}
