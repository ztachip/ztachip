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

// Reference kernel functions for LLM

#ifndef _TARGET_KERNELS_REF_LLM_M_H_
#define _TARGET_KERNELS_REF_LLM_M_H_

#include "stdint.h"
#include <string.h>
#include "../../../base/types.h"
#include "../../../base/tensor.h"

#ifdef __cplusplus
extern "C" {
#endif

// Synchronous counterpart of the accelerator completion wait.
extern void kernel_ref_llm_done(void);

extern void kernel_ref_llm_matmul_q4_exe(int _req_id,int N,int D,int gs,int16_t *x_v,float16_t *x_s,
                                          uint8_t *w_v,float16_t *w_s,float16_t *result);
extern void kernel_ref_llm_matmul_q8_exe(int _req_id,int N,int D,int gs,int16_t *x_v,float16_t *x_s,
                                          uint8_t *w_v,float16_t *w_s,float16_t *result);

extern void kernel_ref_llm_quantize_exe(int reqId,int N,void *x,TensorDataType xfmt,float16_t *s,int16_t *q);

// Strides count FP32 elements. Values and scales are written in row-major order.
extern void kernel_ref_llm_quantize_reorder_strided(int reqId,int N,int D,const float *x,
                                                   float16_t *s,int16_t *q,int rowStride,int colStride);

// One selected row: signed INT8[N], IEEE FP16 scales[N/32] -> IEEE FP16[N].
// N is a positive multiple of 32. No allocation, table expansion, or reordering.

extern void kernel_ref_llm_token_embedding_exe(int reqId,int N,int gs,
                                               const int8_t *weight,
                                               const float16_t *scales,
                                               float16_t *output);

extern void kernel_ref_llm_rms_exe(int reqId,int N,float N_reciprocal,float16_t *x,bool x_is_fp16,float16_t *o,float *w);

extern void kernel_ref_llm_layer_norm_exe(int reqId,int tokens,int N,float N_reciprocal,
                                        const float *x,float *o,const float *w,
                                        const float *b,float epsilon);

// PC learned weights: signed INT8 with IEEE FP16 scales per 32 weights.

extern void kernel_ref_llm_linear_exe(int req_id,
                                        int tokens,
                                        int input,
                                        int output,
                                        int _GS,
                                        int16_t* x_v,
                                        float16_t* x_s,
                                        int8_t* w_v,
                                        float16_t* w_s,
                                        float* y,
                                        float* bias,
                                        float scale);

// PC attention retains the original INT16/BFLOAT16 implementation.

extern void kernel_ref_llm_linear_i16_exe(int req_id,
                                        int tokens,
                                        int input,
                                        int output,
                                        int _GS,
                                        int16_t* x_v,
                                        float16_t* x_s,
                                        int16_t* w_v,
                                        float16_t* w_s,
                                        float* y,
                                        float* bias,
                                        float scale);

// inputStride counts INT16 elements and outputStride counts FP32 elements.
extern void kernel_ref_llm_linear_i16_strided_exe(int reqId,int tokens,int N,int D,int gs,
                                                 int16_t *x,float16_t *xs,int16_t *w,float16_t *ws,
                                                 float *y,float *bias,float scale,int inputStride,int outputStride);

extern void kernel_ref_llm_dot_product_exe(int reqId,int N,int K,float16_t *x1,float16_t *_x2,int _x2_dim,float16_t *_y,float scale);

extern void kernel_ref_llm_dot_product2_exe(int reqId,int N,int _K,float16_t *x1,float16_t *x2,int x2_dim,float16_t *_y);

extern void kernel_ref_llm_rope_exe(int reqId,int N,float *fcr,float *fci,float16_t *v,float16_t *y);

extern void kernel_ref_llm_cosine_exe(int reqId,int N,float *x,float scale,float *y);

extern void kernel_ref_llm_sine_exe(int reqId,int N,float *x,float scale,float *y);

extern void kernel_ref_llm_residual_exe(int reqId,int N,float16_t *x,bool x_is_fp16,float16_t *y,float16_t *xb);

extern void kernel_ref_llm_f32_residual_exe(int reqId,int N,const float *x,float *y,const float *xb);

extern void kernel_ref_llm_SwiGLU_exe(int reqId,float16_t *hb,float16_t *hb2,int N);

extern void kernel_ref_llm_f32_SwiGLU_exe(int reqId,float *hb,float *hb2,int N);

extern void kernel_ref_llm_f32_gelu_exe(float *x,int N);

extern void kernel_ref_llm_softmax_exe(float16_t *x,int N);

extern void kernel_ref_llm_f32_softmax_exe(float *x,int N);

extern int kernel_ref_llm_find_max(float16_t *x,uint32_t N);

extern int kernel_ref_llm_find_k_max(float16_t* x, uint32_t _N_, int K, float scale, int* top, float* topp);

// BF16 output matches kernel_llm_find_k_max. Equal scores retain input order.
extern int kernel_ref_llm_find_k_max_bf16(float16_t *x,uint32_t N,int K,float scale,int *top,float16_t *topp);

extern void kernel_ref_llm_projection_exe(int reqId,int8_t *image,float *output,int16_t *weight,float *weight_scale,float *position,int imageWidth,int imageHeight);

extern void kernel_ref_llm_f32_pixel_shuffle_exe(int reqId,int grid,int width,int scale,
                                               const float *x,float *y);

#ifdef __cplusplus
}
#endif
#endif
