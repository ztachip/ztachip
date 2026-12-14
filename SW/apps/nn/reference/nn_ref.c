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
 * @file nn_ref.c
 * @brief Scalar NN reference kernels for PC and RISC-V.
 *
 * See the corresponding entry points in ../kernels and the files conv.p,
 * fcn.p and objdet.p there for the PCORE arithmetic. The CPU versions
 * write only active tensor elements. See nn_ref.h for buffer layouts.
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../base/zta.h"
#include "../kernels/nn.h"
#include "../kernels/conv.h"
#include "../kernels/fcn.h"
#include "nn_ref.h"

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


// The first word in ztaBuildSpuBundle is a count, not part of table 0.
static const int16_t *tables(unsigned int address,int count) {
   const int16_t *bundle=(const int16_t *)(uintptr_t)address;
   assert(bundle && bundle[0] >= count);
   (void)count;
   return bundle+1;
}

// NeuralNetLayerConv2D::GenBias subtracts the activation bias before
// splitting. Both parts are signed. Multiplication also handles a negative
// high word without relying on a left shift of a negative integer.
static int32_t bias_value(int16_t hi,int16_t lo) {
   return (int32_t)hi*(1<<(DATA_BIT_WIDTH-2))+lo;
}

// Convolution and inner product use the same three remaps. Tables 1 and
// 2 are evaluated on bytes, so compute each of their 256 results once.
typedef struct {
   const int16_t *activation;
   int16_t input[256];
   int16_t weight[256];
} ConvTables;

static void prepare_tables(ConvTables *t,unsigned int stream) {
   t->activation=tables(stream,3);
   for(int i=0;i < 256;i++) {
      t->input[i]=(int16_t)remap(t->activation+SPU_LOOKUP_SIZE,i);
      t->weight[i]=(int16_t)remap(t->activation+2*SPU_LOOKUP_SIZE,i);
   }
}

// The shifted accumulator passes through a signed 16-bit PCORE register
// before the SPU saturates its input to 12 bits and applies table 0.
static uint8_t activate(const ConvTables *t,int32_t sum,int scale) {
   int v=signed_bits(floor_shift(sum,scale),DATA_BIT_WIDTH);
   return (uint8_t)remap(t->activation,v);
}

// See GenConvolutionWeight in ../nn_conv2d.cpp for the packed filter order.
static void convolution(const uint8_t *coef,const int16_t *hi,const int16_t *lo,
                        const uint8_t *input,uint8_t *flat,uint8_t *interleaved,
                        int ksz,int outputs,int outDim,int inputs,int inDim,
                        int padByte,int scale,unsigned int stream,int groups,
                        int stride,int pad,int inFmt,int outFmt,int depthwise) {
   ConvTables t;
   const int taps=ksz*ksz;
   const int paddedOutputs=((outputs+VECTOR_WIDTH-1)/VECTOR_WIDTH)*VECTOR_WIDTH;
   const int inPlane=inDim*inDim;
   const int outPlane=outDim*outDim;
   assert(groups > 0 && inputs%groups==0 && outputs%groups==0);
   assert(!depthwise || inputs==outputs);
   assert(padByte >= 0 && padByte <= 255);
   const int channels=depthwise ? 1 : inputs/groups;
   prepare_tables(&t,stream);
   for(int oc=0;oc < outputs;oc++) {
      const int first=depthwise ? oc : (oc/(outputs/groups))*channels;
      const int block=(oc/VECTOR_WIDTH)*taps*VECTOR_WIDTH+oc%VECTOR_WIDTH;
      const int32_t bias=bias_value(hi[oc],lo[oc]);
      for(int y=0;y < outDim;y++) {
         for(int x=0;x < outDim;x++) {
            int32_t sum=bias;
            int pixel=y*outDim+x;
            if(ksz==1) {
               // Pointwise convolution consumes one flat pixel per plane.
               for(int c=0;c < channels;c++) {
                  int v=input[(size_t)(first+c)*inPlane+pixel];
                  sum+=t.input[v]*t.weight[coef[(size_t)c*paddedOutputs+block]];
               }
            } else {
               for(int c=0;c < channels;c++) {
                  const uint8_t *filter=coef+(size_t)c*paddedOutputs*taps+block;
                  for(int ky=0;ky < ksz;ky++) {
                     int iy=y*stride+ky-pad;
                     for(int kx=0;kx < ksz;kx++) {
                        int ix=x*stride+kx-pad;
                        int v=padByte;
                        if(iy >= 0 && iy < inDim && ix >= 0 && ix < inDim) {
                           int pos=iy*inDim+ix;
                           if(inFmt==kTensorFormatInterleaved)
                              v=input[(size_t)pos*inputs+first+c];
                           else
                              v=input[(size_t)(first+c)*inPlane+pos];
                        }
                        int coeff=filter[(ky*ksz+kx)*VECTOR_WIDTH];
                        sum+=t.input[v]*t.weight[coeff];
                     }
                  }
               }
            }
            uint8_t value=activate(&t,sum,scale);
            if(outFmt!=kTensorFormatInterleaved)
               flat[(size_t)oc*outPlane+pixel]=value;
            if(outFmt!=kTensorFormatFlat)
               interleaved[(size_t)pixel*outputs+oc]=value;
         }
      }
   }
}

// See kernel_convolution_exe in ../kernels/conv.m.
void kernel_ref_convolution_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   unsigned int _top_interleave,
   int _ksz,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   int _input_offset,
   int _activation_scale,
   unsigned int _stream,
   int _group,
   int _stride,
   int _pad,
   int _conv_dx,
   int _dycnt,
   int _groupsz,
   int _in_interleave,
   int _out_interleave
) {
   (void)_req_id;
   (void)_conv_dx;
   (void)_dycnt;
   (void)_groupsz;
   assert(_ksz==3 || (_ksz==1 && _stride==1 && _pad==0 && _botdim==_topdim));
   assert(_in_interleave==kTensorFormatFlat);
   convolution((const uint8_t *)(uintptr_t)_coef,(const int16_t *)(uintptr_t)_biasHi,
               (const int16_t *)(uintptr_t)_biasLo,(const uint8_t *)(uintptr_t)_bot,
               (uint8_t *)(uintptr_t)_top,(uint8_t *)(uintptr_t)_top_interleave,
               _ksz,_topcnt,_topdim,_botcnt,_botdim-2*_pad,
               -_input_offset,_activation_scale,_stream,_group,_stride,_pad,
               _in_interleave,_out_interleave,0);
}

// See kernel_convolution_depthwise_exe in ../kernels/conv.m.
void kernel_ref_convolution_depthwise_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   unsigned int _top_interleave,
   int _ksz,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   int _input_offset,
   int _activation_scale,
   unsigned int _stream,
   int _group,
   int _stride,
   int _pad,
   int _conv_dx,
   int _dycnt,
   int _groupsz,
   int _in_interleave,
   int _out_interleave
) {
   (void)_req_id;
   (void)_conv_dx;
   (void)_dycnt;
   (void)_groupsz;
   (void)_input_offset;
   (void)_out_interleave;
   assert(_ksz==3 && _group==1);
   convolution((const uint8_t *)(uintptr_t)_coef,(const int16_t *)(uintptr_t)_biasHi,
               (const int16_t *)(uintptr_t)_biasLo,(const uint8_t *)(uintptr_t)_bot,
               (uint8_t *)(uintptr_t)_top,(uint8_t *)(uintptr_t)_top_interleave,
               _ksz,_topcnt,_topdim,_botcnt,_botdim-2*_pad,
               0,_activation_scale,_stream,_group,_stride,_pad,
               _in_interleave,kTensorFormatFlat,1);
}

// See kernel_innerProduct_exe in ../kernels/fcn.m.
void kernel_ref_innerProduct_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   int _topcnt,
   int _botcnt,
   int _coeftopcnt,
   int _coefbotcnt,
   unsigned int _stream,
   int _top_scale,
   int _num_pcore,
   int _num_thread
) {
   const uint8_t *coef=(const uint8_t *)(uintptr_t)_coef;
   const int16_t *hi=(const int16_t *)(uintptr_t)_biasHi;
   const int16_t *lo=(const int16_t *)(uintptr_t)_biasLo;
   const uint8_t *input=(const uint8_t *)(uintptr_t)_bot;
   uint8_t *output=(uint8_t *)(uintptr_t)_top;
   ConvTables t;
   (void)_req_id;
   (void)_num_pcore;
   (void)_num_thread;
   (void)_coefbotcnt;
   assert(_coeftopcnt >= _topcnt && _coefbotcnt*IP_CHUNK_SIZE >= _botcnt);
   prepare_tables(&t,_stream);
   for(int oc=0;oc < _topcnt;oc++) {
      int32_t sum=bias_value(hi[oc],lo[oc]);
      int block=(oc/VECTOR_WIDTH)*VECTOR_WIDTH*IP_CHUNK_SIZE+oc%VECTOR_WIDTH;
      for(int c=0;c < _botcnt;c+=IP_CHUNK_SIZE) {
         const uint8_t *row=coef+(size_t)c*_coeftopcnt+block;
         for(int j=0;j < IP_CHUNK_SIZE && c+j < _botcnt;j++)
            sum+=t.input[input[c+j]]*t.weight[row[j*VECTOR_WIDTH]];
      }
      output[oc]=activate(&t,sum,_top_scale);
   }
}

// See kernel_add_exe in ../kernels/conv.m.
void kernel_ref_add_exe(
   unsigned int _req_id,
   int _size,
   unsigned int _input_0,
   unsigned int _input_1,
   unsigned int _output,
   unsigned int _stream
) {
   const uint8_t *a=(const uint8_t *)(uintptr_t)_input_0;
   const uint8_t *b=(const uint8_t *)(uintptr_t)_input_1;
   uint8_t *out=(uint8_t *)(uintptr_t)_output;
   const int16_t *t=tables(_stream,3);
   (void)_req_id;
   for(int i=0;i < _size;i++) {
      int x=remap(t+SPU_LOOKUP_SIZE,a[i]);
      int y=remap(t+2*SPU_LOOKUP_SIZE,b[i]);
      out[i]=(uint8_t)remap(t,x+y);
   }
}

// See kernel_Pooling_exe in ../kernels/fcn.m.
void kernel_ref_Pooling_exe(
   unsigned int _req_id,
   unsigned int _bot,
   unsigned int _top,
   int _ksz,
   int _stride,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   unsigned int _stream,
   int _output_shift
) {
   const uint8_t *input=(const uint8_t *)(uintptr_t)_bot;
   uint8_t *output=(uint8_t *)(uintptr_t)_top;
   const int16_t *t=tables(_stream,1);
   const int area=_botdim*_botdim;
   (void)_req_id;
   (void)_ksz;
   (void)_stride;
   (void)_topdim;
   (void)_botcnt;
   assert(_ksz==_botdim && _topdim==1 && _topcnt==_botcnt);
   for(int c=0;c < _topcnt;c++) {
      int32_t sum=0;
      for(int j=0;j < area;j++)
         sum+=input[(size_t)c*area+j];
      output[c]=(uint8_t)remap(t,signed_bits(sum>>_output_shift,DATA_BIT_WIDTH));
   }
}

// See kernel_concatenate_exe in ../kernels/fcn.m.
void kernel_ref_concatenate_exe(
   unsigned int _req_id,
   int _cnt,
   unsigned int *_src,
   int *_copySize,
   unsigned int *_spu,
   unsigned int *_dest
) {
   (void)_req_id;
   for(int i=0;i < _cnt;i++) {
      const uint8_t *src=(const uint8_t *)(uintptr_t)_src[i];
      uint8_t *dst=(uint8_t *)(uintptr_t)_dest[i];
      const int16_t *t=_spu[i] ? tables(_spu[i],1) : NULL;
      for(int j=0;j < _copySize[i];j++)
         dst[j]=t ? (uint8_t)remap(t,src[j]) : src[j];
   }
}

// See kernel_logistic_exe in ../kernels/fcn.m.
void kernel_ref_logistic_exe(
   unsigned int _req_id,
   int _copySize,
   unsigned int _src,
   unsigned int _dest,
   unsigned int _spu
) {
   const uint8_t *src=(const uint8_t *)(uintptr_t)_src;
   uint8_t *dst=(uint8_t *)(uintptr_t)_dest;
   const int16_t *t=tables(_spu,2);
   (void)_req_id;
   for(int i=0;i < _copySize;i++)
      dst[i]=(uint8_t)remap(t,remap(t+SPU_LOOKUP_SIZE,src[i]));
}

// See kernel_objdet_exe in ../kernels/objdet.m.
void kernel_ref_objdet_exe(
    unsigned int _req_id,
    unsigned int _score,
    unsigned int _score_result,
    unsigned int _class_result,
    int _numBoxes,
    int _numClasses
) {
   const uint8_t *scores=(const uint8_t *)(uintptr_t)_score;
   uint8_t *score=(uint8_t *)(uintptr_t)_score_result;
   uint8_t *index=(uint8_t *)(uintptr_t)_class_result;
   (void)_req_id;
   assert(_numClasses > 0 && _numClasses <= 256);
   for(int i=0;i < _numBoxes;i++) {
      const uint8_t *row=scores+(size_t)i*_numClasses;
      int best=0;
      for(int j=1;j < _numClasses;j++) {
         if(row[j] > row[best])
            best=j;
      }
      score[i]=row[best];
      index[i]=(uint8_t)best;
   }
}
