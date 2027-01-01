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

#include <math.h>
#include <stddef.h>
#include <new>
#include <string.h>
#include <assert.h>
#include "../../base/types.h"
#include "../../base/tensor.h"
#include "../../base/graph.h"
#include "kernels/resize.h"
#include "resize.h"

namespace {
// The resize coefficients used to be five independent heap buffers.
// That makes a small input DMA depend on the rest of the application's
// heap layout. A replay with an eight-beat burst starting at 0x410fd0
// crossed a page although the entire RGB frame was aligned. Keep both
// 256-byte filters, both index arrays and the SPU bundle in one page.
// The two-byte count precedes the aligned data read by ztaInitStream.
// One owner also avoids freeing an interior address in Cleanup().
struct alignas(32) ResizeTables {
   int16_t weights[2][NUM_THREAD_PER_CORE*BOX_RESIZE_MAX_FILTER];
   uint8_t first[2][NUM_THREAD_PER_CORE];
   int16_t pad[7];
   int16_t spu[1+2*SPU_LOOKUP_SIZE];
};
static_assert(sizeof(ResizeTables)<=4096, "resize tables exceed a DMA page");
static_assert((offsetof(ResizeTables,spu)+2)%16==0, "SPU payload alignment");
ResizeTables *tablesOf(ZTA_SHARED_MEM owner) {
   uintptr_t p=(uintptr_t)ZTA_SHARED_MEM_VIRTUAL(owner);
   return reinterpret_cast<ResizeTables *>((p+4095)&~uintptr_t(4095));
}
} // namespace

GraphNodeResize::GraphNodeResize() : GraphNode() {
   m_input=0;
   m_output=0;
   m_dst_w=m_dst_h=0;
   m_src_w=m_src_h=0;
   m_nChannel=0;
}

GraphNodeResize::GraphNodeResize(TENSOR *input,TENSOR *output,
                                 int dst_w,int dst_h) :
                                 GraphNode() {
   m_input=0;
   m_output=0;
   m_dst_w=m_dst_h=0;
   m_src_w=m_src_h=0;
   m_nChannel=0;
   Create(input,output,dst_w,dst_h);
}

ZtaStatus GraphNodeResize::Create(TENSOR *input,TENSOR *output,
                                 int dst_w,int dst_h) {
   Cleanup();
   m_rgbPitch=m_cropOffset=0;
   m_dst_w=dst_w;
   m_dst_h=dst_h;
   m_input=input;
   m_output=output;
   return ZtaStatusOk;
}

bool GraphNodeResize::CreateCropRGB(TENSOR *input,TENSOR *output,int x,int y,
                                    int w,int h,int dw,int dh) {
#ifdef ZTA_SIM
   // Retain the independent two-node PC implementation as the oracle.
   return false;
#else
   if(!input || !output) return false;
   const auto &shape=*input->GetDimension();
   if(shape.size()!=3 || shape[0]!=3 || input->GetFormat()!=TensorFormatInterleaved ||
      input->GetObjType()!=TensorObjTypeRGB || input->GetDataType()!=TensorDataTypeUint8)
      return false;
   // These predicates are the register and memory contract of resize_rgb.
   // Require exact tiles, 17..31 source samples per 16 outputs (3 taps)
   // on x. For scale 32 the last thread would still issue the zero-
   // weight third tap. At skip=15 that could address byte 113 of 112.
   // The vertical pass can use its original planar range. Also check
   // for enough real row bytes before and after the last aligned load.
   // Test both margins for any alias alignment, including malloc+8.
   if(dw<=0 || dh<=0 || dw%16 || dh%16 || w<=dw || w>=2*dw ||
      h<=dh || h>2*dh || (w*16)%dw || (h*16)%dh ||
      shape[2]%16 || x<5 || x>shape[2]-w || y<0 || y>shape[1]-h ||
      3*(shape[2]-x-w+w*16/dw)<BOX_RGB_BYTES)
      return false;
   Create(input,output,dw,dh);
   m_src_w=w;
   m_src_h=h;
   m_rgbPitch=3*shape[2];
   m_cropOffset=y*m_rgbPitch+3*x;
   return true;
#endif
}

GraphNodeResize::~GraphNodeResize() {
   Cleanup();
}

// Doing verify stage.
// Build filter parameters for image resizing algorithm...

ZtaStatus GraphNodeResize::Verify() {
   int16_t *filter_p;
   uint8_t *filteri_p;
   float left,right;
   int ileft,iright;
   float left_fraction,right_fraction;
   float filter[8];
   float scale[2];
   int x;

   Cleanup();

   if((*(m_input->GetDimension())).size()!=3) {
      return ZtaStatusFail;   
   }
   if(m_rgbPitch) {
      // CameraGetCapture can supply a new base, never a new layout.
      const auto &shape=*m_input->GetDimension();
      if(m_input->GetFormat()!=TensorFormatInterleaved ||
         m_input->GetObjType()!=TensorObjTypeRGB || shape[0]!=3 ||
         shape[2]*3!=m_rgbPitch || shape[1]<m_cropOffset/m_rgbPitch+m_src_h)
         return ZtaStatusFail;
   } else if(m_input->GetFormat() != TensorFormatSplit) {
      return ZtaStatusFail;
   }
   if(m_input->GetDataType() != TensorDataTypeUint8) {
      return ZtaStatusFail;
   }
   if(!m_rgbPitch) {
      m_src_w=(*(m_input->GetDimension()))[2];
      m_src_h=(*(m_input->GetDimension()))[1];
   }
   m_nChannel=(*(m_input->GetDimension()))[0];

   std::vector<int> dim={m_nChannel,m_dst_h,m_dst_w};
   m_output->Create(TensorDataTypeUint8,TensorFormatSplit,m_input->GetObjType(),dim);

   // The horizontal pass writes exactly one byte per plane, source
   // row and destination x. The vertical pass uses the same pitch.
   // The scratch image starts immediately after the aligned tables.
   const size_t bytes=size_t(m_src_h)*m_dst_w*m_nChannel;
   m_workspace=ztaAllocSharedMem(4095+sizeof(ResizeTables)+bytes);
   if(!m_workspace) return ZtaStatusFail;
   auto *tables=new(tablesOf(m_workspace)) ResizeTables;
   m_scale_denomitor[0]=(BOX_RESIZE_MAX_OUTBUF*m_src_w)/m_dst_w;
   m_scale_denomitor[1]=(BOX_RESIZE_MAX_OUTBUF*m_src_h)/m_dst_h;

   if(m_scale_denomitor[0] > BOX_RESIZE_MAX_INBUF ||
      m_scale_denomitor[1] > BOX_RESIZE_MAX_INBUF) {
      return ZtaStatusFail;
   }
   for(int i=0;i < 2;i++) {
      scale[i]=(float)BOX_RESIZE_MAX_OUTBUF/(float)m_scale_denomitor[i];
      m_filterLen[i]=ceil(1/scale[i])+1;
   }
   if(m_filterLen[0] > BOX_RESIZE_MAX_FILTER ||
      m_filterLen[1] > BOX_RESIZE_MAX_FILTER) {
      assert(0);
      return ZtaStatusFail;
   }

   // Build filter for image resizing
   // Filter determines how much pixel values to combined within a window 
   // in order to create a new scaled down pixel

   for(int i=0;i < 2;i++) {
      filter_p=tables->weights[i];
      filteri_p=tables->first[i];
      for(x=0;x < 16;x++,filter_p+=BOX_RESIZE_MAX_FILTER) {
         int j;
         memset(filter_p,0,BOX_RESIZE_MAX_FILTER*sizeof(int16_t));
         memset(filter,0,sizeof(filter));
         left=x/scale[i];
         right=left+1/scale[i];
         ileft=floor(left);
         left_fraction=(1.0-(left-(int)left));
         iright=floor(right);
         right_fraction=(right-(int)right);
         for(j=ileft;j <= iright;j++) {
            if(j==ileft)
               filter[j-ileft]=left_fraction;
            else if(j==iright)
               filter[j-ileft]=right_fraction;
            else
               filter[j-ileft]=1.0;
         }
         assert((j-ileft) <= m_filterLen[i]);
         for(;j < m_filterLen[i];j++)
            filter[j-ileft]=0;
         for(j=0;j < m_filterLen[i];j++)
            filter_p[j]=(int16_t)(0.5+filter[j]*((float)(1<<BOX_RESIZE_SCALE)));
         filteri_p[x]=(uint8_t)ileft;
      }
   }

   // Build SPU lookup table.
   // This is used for arithmetic scaling of output pixel.

   ZTA_SHARED_MEM bundle=ztaBuildSpuBundle(2,
                       spuCallback,(float *)&scale[0],0,0,
                       spuCallback,(float *)&scale[1],0,0);
   memcpy(tables->spu,ZTA_SHARED_MEM_VIRTUAL(bundle),sizeof(tables->spu));
   ztaFreeSharedMem(bundle);
   return ZtaStatusOk;
}

// Send the resize request to ztachip...

ZtaStatus GraphNodeResize::Execute(int queue,int stepMode) {

   auto *tables=tablesOf(m_workspace);
   kernel_resize_exe(
      (unsigned int)GetJobId(queue),
      (uintptr_t)m_input->GetBuf()+m_cropOffset,
      (uintptr_t)m_output->GetBuf(),
      (uintptr_t)(tables+1),
      (uintptr_t)tables->weights[0],
      (uintptr_t)tables->weights[1],
      (uintptr_t)tables->first[0],
      (uintptr_t)tables->first[1],
      m_filterLen[0],
      m_filterLen[1],
      (uintptr_t)tables->spu,
      m_nChannel,
      m_src_w,
      m_src_h,
      m_dst_w,
      m_dst_h,
      m_scale_denomitor[0],
      m_scale_denomitor[1]
#ifndef ZTA_SIM
      ,m_rgbPitch
#endif
	);

   return ZtaStatusOk;
}

void GraphNodeResize::Cleanup() {
   if(m_workspace) {
      ztaFreeSharedMem(m_workspace);
      m_workspace=nullptr;
   }
}

// Callback to build SPU lookup table
// The table lookup is for output pixel value scaling 

int16_t GraphNodeResize::spuCallback(int16_t input,void *pparm,uint32_t parm,uint32_t) {
   static float scale=0;
   int v;
   if(pparm)
      scale=*((float *)pparm);
   v=(int)((float)input*scale+0.5);
   if(v>255)
      v=255;
   return (int16_t)v;
}
