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

#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include "src/soc.h"
#include "base/zta.h"
#include "base/util.h"
#include "tests/test.h"
#include "apps/color/color.h"
#include "apps/color/kernels/color.h"
#include "apps/color/reference/color_ref.h"

#define MAX_PICT_DIM 1024

// Convert BGR to MONO color

static uint8_t bgr2mono(uint8_t b,uint8_t g,uint8_t r)
{
   int scale=9;
   int32_t _mono;
   int round;

   round=(1<<(scale-1));
   _mono= ((int32_t)r)*154+((int32_t)g)*302+((int32_t)b)*56;
   _mono=((_mono+round)>>scale);
   if(_mono < 0)
      _mono=0;
   else if(_mono > 255)
      _mono=255;
   return (uint8_t)_mono;
}

// Test color conversion

int test_color()
{
   ZTA_SHARED_MEM input_share;
   ZTA_SHARED_MEM output_share;
   uint8_t *input,*output;
   int src_w,src_h;
   int ii;
   uint8_t *split_result,*interleave_result;
   int srcfmt,dstfmt;
   int srcorder,dstorder;
   int dst_w,dst_h;
   int dst_x,dst_y;
   int x_off,y_off;
   int clip_w,clip_h;
   int r,c;
   int crop;
   uint8_t blue,green,red;
   TENSOR inputTensor,outputTensor;
   TensorObjType srcColorSpace,dstColorSpace;
   TensorFormat destFormat;
   Graph graph;

   input_share=ztaAllocSharedMem(4*MAX_PICT_DIM*MAX_PICT_DIM);
   output_share=ztaAllocSharedMem(4*MAX_PICT_DIM*MAX_PICT_DIM);
   input=(uint8_t *)ZTA_SHARED_MEM_VIRTUAL(input_share);
   output=(uint8_t *)ZTA_SHARED_MEM_VIRTUAL(output_share);
   split_result=(uint8_t *)malloc(MAX_PICT_DIM*MAX_PICT_DIM*3);
   interleave_result=(uint8_t *)malloc(MAX_PICT_DIM*MAX_PICT_DIM*3);

   for(src_w=16,src_h=16;src_w < 130;src_w+=2,src_h+=2) {
      for(crop=0;crop <= 8;crop++) {
      clip_w = src_w-crop;
      clip_h = src_h-crop;
      x_off=(src_w-clip_w)/2;
      y_off=(src_h-clip_h)/2;
      dst_x=0;
      dst_y=0;
      dst_w=clip_w;
      dst_h=clip_h;

      for(ii=0;ii < 16;ii++) {
    	  switch(ii) {
            case 0:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorBGR;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeBGR;
               destFormat=TensorFormatInterleaved;
               break;
            case 1:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorBGR;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeBGR;
               destFormat=TensorFormatSplit;
               break;
            case 2:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorBGR;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeBGR;
               destFormat=TensorFormatInterleaved;
               break;
            case 3:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorBGR;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeBGR;
               destFormat=TensorFormatSplit;
               break;
            case 4:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtSingle;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochromeSingleChannel;
               destFormat=TensorFormatSplit;
               break;
            case 5:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtSingle;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochromeSingleChannel;
               destFormat=TensorFormatSplit;
               break;
            case 6:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtSingle;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochromeSingleChannel;
               destFormat=TensorFormatSplit;
               break;
            case 7:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtSingle;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochromeSingleChannel;
               destFormat=TensorFormatSplit;
               break;
            case 8:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatInterleaved;
               break;
            case 9:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatSplit;
               break;
            case 10:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatSplit;
               break;
            case 11:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorRGB;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeRGB;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatInterleaved;
               break;
            case 12:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatInterleaved;
               break;
            case 13:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatSplit;
               break;
            case 14:
               srcfmt=kChannelFmtInterleave;
               dstfmt=kChannelFmtSplit;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatSplit;
               break;
            default:
               srcfmt=kChannelFmtSplit;
               dstfmt=kChannelFmtInterleave;
               srcorder=kChannelColorBGR;
               dstorder=kChannelColorMono;
               srcColorSpace=TensorObjTypeBGR;
               dstColorSpace=TensorObjTypeMonochrome;
               destFormat=TensorFormatInterleaved;
               break;

         }
         for(r=0;r < src_h;r++) {
            for(c=0;c < src_w;c++) {
               split_result[(r*src_w+c)]=(uint8_t)(r*100+c);
               split_result[(r*src_w+c)+src_w*src_h]=(uint8_t)(r*100+c+1);
               split_result[(r*src_w+c)+2*src_w*src_h]=(uint8_t)(r*100+c+2);

               interleave_result[3*(r*src_w+c)+0]=(uint8_t)(r*100+c);
               interleave_result[3*(r*src_w+c)+1]=(uint8_t)(r*100+c+1);
               interleave_result[3*(r*src_w+c)+2]=(uint8_t)(r*100+c+2);
            }
         }
         if(srcfmt==kChannelFmtInterleave)
            memcpy(input,interleave_result,src_w*src_h*3);
         else
            memcpy(input,split_result,src_w*src_h*3);

         ZtaStatus rc;
         std::vector<int> dim={3,src_w,src_h};
         inputTensor.Create(TensorDataTypeUint8,
                            (srcfmt==kChannelFmtInterleave)?TensorFormatInterleaved:TensorFormatSplit,
                             srcColorSpace,
                             dim);
         if(srcfmt==kChannelFmtInterleave)
            memcpy(inputTensor.GetBuf(),interleave_result,src_w*src_h*3);
         else
             memcpy(inputTensor.GetBuf(),split_result,src_w*src_h*3);
         GraphNodeColorAndReshape node;
         rc=node.Create(&inputTensor,&outputTensor,dstColorSpace,destFormat,TensorDataTypeUint8,x_off,y_off,clip_w,clip_h,dst_x,dst_y,dst_w,dst_h);
         assert(rc==ZtaStatusOk);
         graph.Clear();
         graph.Add(&node);
         rc=graph.Verify();
         FLUSH_DATA_CACHE();
         assert(rc==ZtaStatusOk);
         graph.Prepare();
         graph.RunUntilCompletion();
         FLUSH_DATA_CACHE();

         output=(uint8_t *)outputTensor.GetBuf();

         if(dstorder!=kChannelColorMono && dstfmt==kChannelFmtSplit) {
            for(r=0;r < clip_h;r++) {
               for(c=0;c < clip_w;c++) {
                  if(output[r*clip_w+c] != (uint8_t)((r+y_off)*100+(c+x_off))) {
                     TEST_FAIL();
                  }
                  if(output[clip_w*clip_h*1+r*clip_w+c] != (uint8_t)((r+y_off)*100+(c+x_off)+1)) {
                     TEST_FAIL();
                  }
                  if(output[clip_w*clip_h*2+r*clip_w+c] != (uint8_t)((r+y_off)*100+(c+x_off)+2)) {
                     TEST_FAIL();
                  }
               }
            }
         } else if(dstorder!=kChannelColorMono && dstfmt==kChannelFmtInterleave) {
            for(r=0;r < clip_h;r++) {
               for(c=0;c < clip_w;c++) {
                  if(output[3*(r*clip_w+c)+0] != (uint8_t)((r+y_off)*100+(c+x_off))) {
                     TEST_FAIL();
                  }
                  if(output[3*(r*clip_w+c)+1] != (uint8_t)((r+y_off)*100+(c+x_off)+1)) {
                     TEST_FAIL();
                  }
                  if(output[3*(r*clip_w+c)+2] != (uint8_t)((r+y_off)*100+(c+x_off)+2)) {
                     TEST_FAIL();
                  }
               }
            }
         } else {
            // Check for monochrome result....
            for(r=0;r < clip_h;r++) {
               for(c=0;c < clip_w;c++) {
                  uint8_t mono;
                  if(srcorder==kChannelColorBGR) {
                     blue=(uint8_t)((r+y_off)*100+(c+x_off));
                     green=(uint8_t)((r+y_off)*100+(c+x_off)+1);
                     red=(uint8_t)((r+y_off)*100+(c+x_off)+2);
                  } else {
                     red=(uint8_t)((r+y_off)*100+(c+x_off));
                     green=(uint8_t)((r+y_off)*100+(c+x_off)+1);
                     blue=(uint8_t)((r+y_off)*100+(c+x_off)+2);
                  }
                  mono=bgr2mono(blue,green,red);
                  if(dstfmt==kChannelFmtInterleave) {
                     if(output[3*(r*clip_w+c)+0] != mono || output[3*(r*clip_w+c)+1] != mono || output[3*(r*clip_w+c)+2] != mono) {
                        TEST_FAIL();
                     }
                  } else if(dstfmt==kChannelFmtSplit) {
                     if(output[(r*clip_w+c)] != mono ||
                        output[(r*clip_w+c)+clip_w*clip_h] != mono ||
                        output[(r*clip_w+c)+clip_w*clip_h*2] != mono) {
                        TEST_FAIL();
                     }
                  } else {
                     if(output[(r*clip_w+c)] != bgr2mono(blue,green,red)) {
                        TEST_FAIL();
                     }
                  }
               }
            }
         }

         // Reuse the original shared output buffer for the reference copy.
         uint8_t *ref=(uint8_t *)ZTA_SHARED_MEM_VIRTUAL(output_share);
         memset(ref,0xa5,outputTensor.GetBufLen());
         kernel_ref_copy_exe(0,(uintptr_t)inputTensor.GetBuf(),(uintptr_t)ref,
                             clip_w,clip_h,srcfmt,srcorder,dstfmt,dstorder,
                             src_w,src_h,x_off,y_off,dst_x,dst_y,dst_w,dst_h,0);
         if(memcmp(ref,output,outputTensor.GetBufLen()) != 0) {
            TEST_FAIL();
         }
      }
   }
   }
   free(interleave_result);
   free(split_result);
   ztaFreeSharedMem(input_share);
   ztaFreeSharedMem(output_share);
   return 0;
}

// test color space conversion

int test_yuyv_to_bgr() {
   uint8_t *output;
   int src_w,src_h;
   int ii,size;
   char fname[256];
   FILE *fp;
   int fmt;
   int order;
   int dst_w,dst_h;
   int x_off,y_off;
   int crop;
   ZtaStatus rc;
   TENSOR inputTensor,outputTensor;
   GraphNodeColorAndReshape graphNode;
   Graph graph;

   for(src_w=100,src_h=100;src_w <= 100;src_w+=2,src_h+=2) {
      if(src_w==128) {
         src_w=640;
         src_h=480;
      }
      for(crop=0;crop <= 8;crop+=2) {
         dst_w = src_w-crop;
         dst_h = src_h-crop;
         x_off=(src_w-dst_w)/2;
         x_off=(x_off/2)*2;
         y_off=(src_h-dst_h)/2;
         y_off=(y_off/2)*2;

         for(ii=0;ii < 4;ii++) {
            switch(ii) {
               case 0:
                  fmt=kChannelFmtSplit;order=kChannelColorRGB;
                  break;
               case 1:
                  fmt=kChannelFmtSplit;order=kChannelColorBGR;
                  break;
               case 2:
                  fmt=kChannelFmtInterleave;order=kChannelColorRGB;
                  break;
               default:
                  fmt=kChannelFmtInterleave;order=kChannelColorBGR;
                  break;
            }

            // Read input image...

            std::vector<int> dim={1,src_h,src_w};
            rc=inputTensor.Create(TensorDataTypeUint16,TensorFormatSplit,TensorObjTypeYUYV,dim);
            assert(rc==ZtaStatusOk);

            sprintf(fname,"color_conversion_%d_%d_in.bin",src_w,src_h);
            fp=fopen(fname,"rb");
            assert(fp);
            size=fread(inputTensor.GetBuf(),1,src_w*src_h*2,fp);
            assert(size==(src_w*src_h*2));
            fclose(fp);

            rc=graphNode.Create(
                     &inputTensor,
                     &outputTensor,
                     (order==kChannelColorRGB)?TensorObjTypeRGB:TensorObjTypeBGR,
                     (fmt==kChannelFmtSplit)?TensorFormatSplit:TensorFormatInterleaved,
                     TensorDataTypeUint8,
                     x_off,
                     y_off,
                     dst_w,
                     dst_h);
            assert(rc==ZtaStatusOk);

            graph.Clear();
            graph.Add(&graphNode);
            rc=graph.Verify();
            assert(rc==ZtaStatusOk);
            FLUSH_DATA_CACHE();
            graph.Prepare();
            graph.RunUntilCompletion();
            FLUSH_DATA_CACHE();

            output=(uint8_t *)outputTensor.GetBuf();

            std::vector<uint8_t> ref(outputTensor.GetBufLen(),0xa5);
            kernel_ref_yuyv2rgb_exe(0,(uintptr_t)inputTensor.GetBuf(),(uintptr_t)ref.data(),0,
                                   dst_w,dst_h,fmt,order,src_w,src_h,x_off,y_off,
                                   0,0,dst_w,dst_h);
            if(memcmp(ref.data(),output,outputTensor.GetBufLen()) != 0) {
               TEST_FAIL();
            }
         }
      }
   }
   return 0;
}

// One full batch and a tail. Source and destination have different
// pitches. Both cross a page on the first scan line. Compare the
// complete rows so a rounded-up store into the margin also fails.
static void testStrip() {
   constexpr int pitch=768, width=960, count=19;
   alignas(4096) static uint8_t atlas[4096+16*pitch],out[4096+16*width];
   uint8_t *base=atlas+4096-8,*row=out+4096-8;
   for(int i=0;i<16*pitch;i++) base[i]=(uint8_t)(i*13+i/pitch);
   memset(row-8,0xa5,16*width+16);
   unsigned int tiles[count];
   for(int k=0;k<count;k++) tiles[k]=(uintptr_t)(base+48*((k*7+3)%16));
   FLUSH_DATA_CACHE();
   kernel_rgb16_strip(ztaGetNextJobId(0),tiles,count,pitch,(uintptr_t)row,width);
   while(!ztaIsJobQueueDone(0)) {}
   FLUSH_DATA_CACHE();
   for(int i=-8;i<16*width+8;i++) {
      int x=i%width,y=i/width;
      uint8_t expected=(i<0 || y>=16 || x>=count*48)?0xa5:
         base[y*pitch+48*((x/48*7+3)%16)+x%48];
      if(row[i]!=expected) test_fail(46000000+i,expected,row[i]);
   }
}

// Exercise the full-frame camera conversion used before object detection.
// The second HART reads across a page. Red and blue straddle a boundary
// at the same tile, while green starts half a page further along.
// Strict AXI checking catches a bad burst even if DDR returns the right data.
static void testCameraPlanes() {
   constexpr int w=128, h=16, bytes=3*w*h;
   alignas(4096) static uint8_t src[bytes+16], dst[4096+bytes];
   static uint8_t reference[bytes];
   uint8_t *input=src+8, *output=dst+4096-8;
   for(int i=0;i<bytes;i++) input[i]=(uint8_t)(i*13+i/17);
   memset(output-8,0xa5,bytes+16);
   kernel_ref_copy_exe(0,(uintptr_t)input,(uintptr_t)reference,w,h,
                       kChannelFmtInterleave,kChannelColorRGB,kChannelFmtSplit,kChannelColorRGB,
                       w,h,0,0,0,0,w,h,0);
   FLUSH_DATA_CACHE();
   kernel_copy_exe(ztaGetNextJobId(0),(uintptr_t)input,(uintptr_t)output,w,h,
                   kChannelFmtInterleave,kChannelColorRGB,kChannelFmtSplit,kChannelColorRGB,
                   w,h,0,0,0,0,w,h,0);
   while(!ztaIsJobQueueDone(0)) {}
   FLUSH_DATA_CACHE();
   for(int i=-8;i<bytes+8;i++) {
      int expected=i<0 || i>=bytes ? 0xa5 : reference[i];
      if(output[i]!=expected) test_fail(47000000+i,expected,output[i]);
   }
}

void run_color() {
   testStrip();
   test_yuyv_to_bgr();
   test_color();
   testCameraPlanes();
}
