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
 * @file resize_ref.c
 * @brief CPU counterpart of kernel_resize_exe in ../kernels/resize.m.
 * See ../kernels/resize.p for the resize_box workers.
 * See resize_ref.h for buffers and arguments.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../base/zta.h"
#include "../kernels/resize.h"
#include "resize_ref.h"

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

// Build the Q8 box weights from overlap lengths. One source pixel spans
// 16 units, so each weight is exact in Q8. This is the integer form of
// the left and right fractions computed by GraphNodeResize::Verify.
static int build_filter(int scale,int16_t *weights,uint8_t *indices) {
   const int group=BOX_RESIZE_MAX_OUTBUF;
   int taps=(scale+group-1)/group+1;
   assert(scale >= group && scale <= BOX_RESIZE_MAX_INBUF);
   assert(taps <= BOX_RESIZE_MAX_FILTER);
   for(int i=0;i < group;i++) {
      int left=i*scale;
      int right=left+scale;
      indices[i]=(uint8_t)(left/group);
      for(int k=0;k < taps;k++) {
         int start=(indices[i]+k)*group;
         int end=start+group;
         int overlap=(end < right ? end : right)-(start > left ? start : left);
         weights[i*BOX_RESIZE_MAX_FILTER+k]=(int16_t)(overlap > 0 ?
            overlap*(1<<BOX_RESIZE_SCALE)/group : 0);
      }
   }
   return taps;
}

// GraphNodeResize::spuCallback multiplies by 16/scale, adds 0.5, then
// converts to integer. Interpolate between the scaled endpoints of each
// SPU interval, since scaling the final sum directly can differ by a byte.
static int scale_sample(int v,int scale) {
   int result=(2*v*BOX_RESIZE_MAX_OUTBUF+scale)/(2*scale);
   return result > 255 ? 255 : result;
}

static void build_table(int scale,int16_t *table) {
   for(int i=0;i < SPU_SIZE;i++) {
      int first=signed_bits(i*SPU_REMAINDER,SPU_DATA_WIDTH);
      int a=scale_sample(first,scale);
      int b=scale_sample(first+SPU_REMAINDER-1,scale);
      table[2*i]=(int16_t)((b-a)*SPU_REMAINDER/(SPU_REMAINDER-1));
      table[2*i+1]=(int16_t)a;
   }
}

// Use step 1 for rows and the image pitch for columns. See
// box_resize_horizontal and box_resize_vertical in ../kernels/resize.m.
static void resize_axis(const uint8_t *input,uint8_t *output,int channels,
                        int lines,int srcLen,int dstLen,int step,int inputPitch,int outputPitch,
                        int scale,const int16_t *weights,const uint8_t *indices,int taps,
                        const int16_t *table) {
   int16_t defaultWeights[BOX_RESIZE_MAX_OUTBUF*BOX_RESIZE_MAX_FILTER];
   uint8_t defaultIndices[BOX_RESIZE_MAX_OUTBUF];
   int16_t defaultTable[SPU_LOOKUP_SIZE];
   assert(scale > 0 && scale <= BOX_RESIZE_MAX_INBUF);
   if(!weights) {
      assert(!indices && !taps);
      taps=build_filter(scale,defaultWeights,defaultIndices);
      weights=defaultWeights;
      indices=defaultIndices;
   }
   assert(indices && taps > 0 && taps <= BOX_RESIZE_MAX_FILTER);
   if(!table) {
      build_table(scale,defaultTable);
      table=defaultTable;
   }

   for(int ch=0;ch < channels;ch++) {
      for(int line=0;line < lines;line++) {
         const uint8_t *src=input+(size_t)line*inputPitch;
         uint8_t *dst=output+(size_t)line*outputPitch;
         for(int x=0;x < dstLen;x++) {
            int phase=x%BOX_RESIZE_MAX_OUTBUF;
            int first=(x/BOX_RESIZE_MAX_OUTBUF)*scale+indices[phase];
            const int16_t *filter=weights+phase*BOX_RESIZE_MAX_FILTER;
            int sum=0;
            for(int k=0;k < taps && first+k < srcLen;k++)
               sum+=src[(size_t)(first+k)*step]*filter[k];
            dst[(size_t)x*step]=(uint8_t)remap(table,floor_shift(sum,BOX_RESIZE_SCALE));
         }
      }
      input+=(size_t)lines*srcLen;
      output+=(size_t)lines*dstLen;
   }
}

void kernel_ref_resize_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _temp,
   unsigned int _filter_0,
   unsigned int _filter_1,
   unsigned int _filteri_0,
   unsigned int _filteri_1,
   int _filterLen_0,
   int _filterLen_1,
   unsigned int _spu,
   int _nchannel,
   int _src_w,
   int _src_h,
   int _dst_w,
   int _dst_h,
   int _scale_x,
   int _scale_y
) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_input;
   uint8_t *output=(uint8_t *)(uintptr_t)_output;
   uint8_t *temp=(uint8_t *)(uintptr_t)_temp;
   const int16_t *bundle=(const int16_t *)(uintptr_t)_spu;
   (void)_req_id;
   assert(_src_w > 0 && _src_h > 0 && _dst_w > 0 && _dst_h > 0);
   assert(!bundle || bundle[0] >= 2);

   // The bundle starts with a 16-bit table count followed by tables 0 and 1.
   resize_axis(input,temp,_nchannel,_src_h,_src_w,_dst_w,1,_src_w,_dst_w,
               _scale_x,(const int16_t *)(uintptr_t)_filter_0,
               (const uint8_t *)(uintptr_t)_filteri_0,_filterLen_0,bundle ? bundle+1 : NULL);
   resize_axis(temp,output,_nchannel,_dst_w,_src_h,_dst_h,_dst_w,1,1,
               _scale_y,(const int16_t *)(uintptr_t)_filter_1,
               (const uint8_t *)(uintptr_t)_filteri_1,_filterLen_1,
               bundle ? bundle+1+SPU_LOOKUP_SIZE : NULL);
}
