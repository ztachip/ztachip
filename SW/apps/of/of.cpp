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
#include "../../base/types.h"
#include "../../base/tensor.h"
#include "../../base/graph.h"
#include "kernels/of.h"
#include "of.h"

// Graph node to do optical flow using Lucas-Kanade algorithm
// https://en.wikipedia.org/wiki/Lucas%E2%80%93Kanade_method

GraphNodeOpticalFlow::GraphNodeOpticalFlow() {
   m_input1=0;
   m_x_gradient=0;
   m_y_gradient=0;
   m_t_gradient=0;
   m_x_vect=0;
   m_y_vect=0;
   m_display=0;
   m_spu=0;
}

GraphNodeOpticalFlow::GraphNodeOpticalFlow(TENSOR *input1,
                                          TENSOR *x_gradient,
                                          TENSOR *y_gradient,
                                          TENSOR *t_gradient,
                                          TENSOR *x_vect,
                                          TENSOR *y_vect,
                                          TENSOR *display) : GraphNodeOpticalFlow() {
   Create(input1,x_gradient,y_gradient,t_gradient,x_vect,y_vect,display);
}

GraphNodeOpticalFlow::~GraphNodeOpticalFlow() {
   Cleanup();
}

ZtaStatus GraphNodeOpticalFlow::Create(TENSOR *input1,
                                       TENSOR *x_gradient,
                                       TENSOR *y_gradient,
                                       TENSOR *t_gradient,
                                       TENSOR *x_vect,
                                       TENSOR *y_vect,
                                       TENSOR *display) {
   Cleanup();
   m_input1=input1;
   m_x_gradient=x_gradient;
   m_y_gradient=y_gradient;
   m_t_gradient=t_gradient;
   m_x_vect=x_vect;
   m_y_vect=y_vect;
   m_display=display;
   return ZtaStatusOk;
}


ZtaStatus GraphNodeOpticalFlow::Verify() {
   if((*(m_input1->GetDimension())).size() != 3)
      return ZtaStatusFail;
   for(int i=0;i < 2;i++) {
      m_buffer[i].Clone(m_input1);
   }
   m_bufferHead=0;
   m_input1->Alias(&m_buffer[m_bufferHead]);
   m_w=(*(m_input1->GetDimension()))[2];
   m_h=(*(m_input1->GetDimension()))[1];
   m_nChannel=(*(m_input1->GetDimension()))[0];
   if(m_nChannel != 1)
      return ZtaStatusFail;
   if(m_input1->GetObjType() != TensorObjTypeMonochromeSingleChannel)
      return ZtaStatusFail;
   if((*(m_input1->GetDimension())).size() != 3)
      return ZtaStatusFail;
   if((*(m_input1->GetDimension()))[2] != m_w)
      return ZtaStatusFail;
   if((*(m_input1->GetDimension()))[1] != m_h)
      return ZtaStatusFail;
   if((*(m_input1->GetDimension()))[0] != 1)
      return ZtaStatusFail;
   if(m_input1->GetObjType() != TensorObjTypeMonochromeSingleChannel)
      return ZtaStatusFail;

   std::vector<int> dim={m_h,m_w};
   m_x_gradient->Create(TensorDataTypeInt16,TensorFormatSplit,TensorObjTypeUnknown,dim);
   m_y_gradient->Create(TensorDataTypeInt16,TensorFormatSplit,TensorObjTypeUnknown,dim);
   m_t_gradient->Create(TensorDataTypeInt16,TensorFormatSplit,TensorObjTypeUnknown,dim);
   m_x_vect->Create(TensorDataTypeInt16,TensorFormatSplit,TensorObjTypeUnknown,dim);
   m_y_vect->Create(TensorDataTypeInt16,TensorFormatSplit,TensorObjTypeUnknown,dim);
   std::vector<int> dim2={3,m_h,m_w};
   m_display->Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,dim2);

   m_spu=ztaBuildSpuBundle(4,
                               SpuCallback,(void *)0,0,0,
                               SpuDisplayLeftHorizontalCallback,(void *)0,0,0,
                               SpuDisplayRightHorizontalCallback,(void *)0,0,0,
                               SpuDisplayVerticalCallback,(void *)0,0,0
                               );

   return ZtaStatusOk;
}

ZtaStatus GraphNodeOpticalFlow::Execute(int queue,int stepMode) {
   uintptr_t input[2];
   int curr=m_bufferHead;
   m_bufferHead=(m_bufferHead+1)%2;
   m_input1->Alias(&m_buffer[m_bufferHead]);
   input[0]=(uintptr_t)m_buffer[curr].GetBuf();
   input[1]=(uintptr_t)m_buffer[m_bufferHead].GetBuf();
   kernel_of_exe(
      (unsigned int)GetJobId(queue),
      input,
      (uintptr_t)m_x_gradient->GetBuf(),
      (uintptr_t)m_y_gradient->GetBuf(),
      (uintptr_t)m_t_gradient->GetBuf(),
      (uintptr_t)m_x_vect->GetBuf(),
      (uintptr_t)m_y_vect->GetBuf(),
      (uintptr_t)m_display->GetBuf(),
      (uintptr_t)ZTA_SHARED_MEM_VIRTUAL(m_spu),
      m_w,
      m_h,
      m_w,
      m_h,
      0,
      0,
      m_w,
      m_h
      );
   return ZtaStatusOk;
}

void GraphNodeOpticalFlow::Cleanup() {
   if(m_spu) {
      ztaFreeSharedMem(m_spu);
      m_spu=0;
   } 
}

int16_t GraphNodeOpticalFlow::SpuCallback(int16_t _in,void *pparm,uint32_t parm,uint32_t) {
   int32_t v;
   if(_in==0)
      _in=1;
   v=(int32_t)round((int32_t)(((1048576/32))/(float)_in));
   if(v > 2047)
      return 2047;
   else if(v < -2048)
      return -2048;
   else
      return (int16_t)v;
}

int16_t GraphNodeOpticalFlow::SpuDisplayLeftHorizontalCallback(int16_t _in,void *pparm,uint32_t parm,uint32_t) {
   if(_in<=0)
      _in=0;
   if(_in>=255)
      _in=255;
   return _in;
}


int16_t GraphNodeOpticalFlow::SpuDisplayRightHorizontalCallback(int16_t _in,void *pparm,uint32_t parm,uint32_t) {
   if(_in>=0)
      _in=0;
   else
      _in=-_in;
   if(_in>=255)
      _in=255;
   return _in;
}


int16_t GraphNodeOpticalFlow::SpuDisplayVerticalCallback(int16_t _in,void *pparm,uint32_t parm,uint32_t) {
   if(_in < 0)
      _in=-_in;
   if(_in >= 255)
      _in=255;
   return _in;
}

