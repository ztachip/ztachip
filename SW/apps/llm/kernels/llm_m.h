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

#ifndef _TARGET_KERNELS_LLM_M_H_
#define _TARGET_KERNELS_LLM_M_H_

// Select the kernel API and its matrix layout together. Both graph nodes
// compare the ZUF layout tag with LLM_WEIGHT_LAYOUT before using the weights.
// These IDs match generate_zuf.py for learned INT4 and INT8 matrices.
#define LLM_LAYOUT_ROW_MAJOR 0
#define LLM_LAYOUT_PCORE     1

#ifdef ZTA_SIM
#define LLM_WEIGHT_LAYOUT LLM_LAYOUT_ROW_MAJOR
#include "../reference/llm_ref.h"

// Select the CPU implementations here so graph nodes use the same kernel
// names on both platforms. The reference functions live in llm_ref.c.
// Learned weights and scales are already row-major in SIM_PC files.
#define kernel_llm_token_embedding_exe        kernel_ref_llm_token_embedding_exe
#define kernel_llm_matmul_q4_exe              kernel_ref_llm_matmul_q4_exe
#define kernel_llm_matmul_q8_exe              kernel_ref_llm_matmul_q8_exe
#define kernel_llm_linear_exe                 kernel_ref_llm_linear_exe
#define kernel_llm_projection_exe             kernel_ref_llm_projection_exe

// Attention uses INT16 operands with BF16 scales. Each strided call sees
// a single head in the wider token matrix.
#define kernel_llm_linear_i16_exe             kernel_ref_llm_linear_i16_exe
#define kernel_llm_linear_i16_strided_exe     kernel_ref_llm_linear_i16_strided_exe
#define kernel_llm_dot_product_exe            kernel_ref_llm_dot_product_exe
#define kernel_llm_dot_product2_exe           kernel_ref_llm_dot_product2_exe
#define kernel_llm_quantize_exe               kernel_ref_llm_quantize_exe
#define kernel_llm_quantize_reorder_strided   kernel_ref_llm_quantize_reorder_strided

// A contiguous D-by-N matrix already has the CPU layout. Quantize all
// rows as a single FP32 vector, keeping the same groups of 32 elements.
#define kernel_llm_quantize_reorder(reqId,N,D,x,s,q) \
   kernel_ref_llm_quantize_exe((reqId),(N)*(D),(x),TensorDataTypeFloat32,(s),(q))

// Normalization, position encoding, activations and residuals.
#define kernel_llm_rms_exe                    kernel_ref_llm_rms_exe
#define kernel_llm_layer_norm_exe             kernel_ref_llm_layer_norm_exe
#define kernel_llm_rope_exe                   kernel_ref_llm_rope_exe
#define kernel_llm_cosine_exe                 kernel_ref_llm_cosine_exe
#define kernel_llm_sine_exe                   kernel_ref_llm_sine_exe
#define kernel_llm_SwiGLU_exe                 kernel_ref_llm_SwiGLU_exe
#define kernel_llm_f32_SwiGLU_exe             kernel_ref_llm_f32_SwiGLU_exe
#define kernel_llm_f32_gelu_exe               kernel_ref_llm_f32_gelu_exe
#define kernel_llm_softmax_exe                kernel_ref_llm_softmax_exe
#define kernel_llm_f32_softmax_exe            kernel_ref_llm_f32_softmax_exe
#define kernel_llm_residual_exe               kernel_ref_llm_residual_exe
#define kernel_llm_f32_residual_exe           kernel_ref_llm_f32_residual_exe
#define kernel_llm_f32_pixel_shuffle_exe      kernel_ref_llm_f32_pixel_shuffle_exe

// Sampling expects BF16 scores. The legacy FP32 top-K entry is a stub.
#define kernel_llm_find_max                   kernel_ref_llm_find_max
#define kernel_llm_find_k_max                 kernel_ref_llm_find_k_max_bf16

// All CPU writes are visible when the reference function returns.
#define kernel_llm_done                       kernel_ref_llm_done

#else
#define LLM_WEIGHT_LAYOUT LLM_LAYOUT_PCORE

#include "stdint.h"
#include "../../../base/types.h"
#include "../../../base/tensor.h"

#ifdef __cplusplus
extern "C" {
#endif


extern void kernel_llm_matmul_q4_exe(int _req_id,
                                int N,int D,int GS,
                                int16_t *x_v,
                                float16_t *x_s,
                                uint8_t *w_v,
                                float16_t *w_s,
                                float16_t *result);
                                
extern void kernel_llm_matmul_q8_exe(int _req_id,
                                int N,int D,int GS,
                                int16_t *x_v,
                                float16_t *x_s,
                                uint8_t *w_v,
                                float16_t *w_s,
                                float16_t *result);

extern void kernel_llm_linear_exe(
                                int _req_id,
                                int tokens,
                                int N,
                                int D,
                                int GS, 
                                int16_t *x_v,
                                float16_t *x_s,
                                int8_t *w_v,
                                float16_t *w_s,
                                float *result,
                                float *bias,
                                float scale);

extern void kernel_llm_linear_i16_exe(
                                int _req_id,
                                int tokens,
                                int N,
                                int D,
                                int GS, 
                                int16_t *x_v,
                                float16_t *x_s,
                                int16_t *w_v,
                                float16_t *w_s,
                                float *result,
                                float *bias,
                                float scale);

// Strided token rows; logical matrix dimensions remain N (input) and D (output).
// input_stride is in INT16 elements and must be >= N and divisible by GS.
// The activation-scale row stride is input_stride/GS BF16 elements.
// output_stride is in float elements and must be >= D.

extern void kernel_llm_linear_i16_strided_exe(
                                int _req_id,
                                int tokens,
                                int N,
                                int D,
                                int GS,
                                int16_t *x_v,
                                float16_t *x_s,
                                int16_t *w_v,
                                float16_t *w_s,
                                float *result,
                                float *bias,
                                float scale,
                                int input_stride,
                                int output_stride);

extern void kernel_llm_f32_gelu_exe(float *x,int N);

// SCRATCH addresses in bytes. Ten-query integer attention uses one
// 100-element FP32 row and a 2048-byte temporary buffer per exp call.
// The reciprocal helper takes three disjoint buffers of at least 10 floats.
extern void kernel_llm_exp100(uint32_t score,uint32_t weights,uint32_t work);
extern void kernel_llm_reciprocal10(uint32_t src,uint32_t dst,uint32_t temp);

extern void kernel_llm_dot_product_exe(int reqId,int N,int K,float16_t *x1,float16_t *_x2,int _x2_dim,float16_t *_y,float scale);

extern void kernel_llm_quantize_exe(int reqId,int N,void *x,TensorDataType xmt,float16_t *s,int16_t *q);

extern void kernel_llm_dot_product2_exe(int reqId,int N,int K,float16_t *x1,float16_t *_x2,int _x2_dim,float16_t *_y);

extern void kernel_llm_cosine_exe(int reqId,int N,float *x,float scale,float *y);

extern void kernel_llm_sine_exe(int reqId,int N,float *x,float scale,float *y);

extern void kernel_llm_SwiGLU_exe(int reqId,float16_t *hb,float16_t *hb2,int N); 

extern void kernel_llm_f32_SwiGLU_exe(int reqId,float *hb,float *hb2,int N);

extern void kernel_llm_softmax_exe(float16_t *x,int N);

extern void kernel_llm_f32_softmax_exe(float *x,int N);

extern void kernel_llm_rms_exe(int reqId,int N,float N_reciprocal,float16_t *x,bool x_is_fp16,float16_t *o,float *w);

extern void kernel_llm_rope_exe(int reqId,int N,float *fcr,float *fci,float16_t *v,float16_t *y);

extern void kernel_llm_residual_exe(int reqId,int N,float16_t *x,bool x_is_fp16,float16_t *y,float16_t *xb);

extern void kernel_llm_f32_residual_exe(int reqId,int N,const float *x,float *y,const float *xb);

extern int kernel_llm_find_max(float16_t *x,uint32_t N);

extern int kernel_llm_find_k_max(float16_t *x,uint32_t N,int K,float scale,int *top,float16_t *topp);

extern void kernel_llm_done();

extern void kernel_llm_layer_norm_exe(int reqId,int tokens,int N,float N_reciprocal,
                                const float *x,float *o,const float *w,
                                const float *b,float epsilon);

extern void kernel_llm_f32_pixel_shuffle_exe(int reqId,int grid,int width,int scale,
                                       const float *x,float *y);

extern void kernel_llm_projection_exe(int reqId,int8_t *img,float *output,int16_t *weight,
                                 float *weight_scale,float *position,int imageWidth,int imageHeight);

extern void kernel_llm_quantize_reorder(int reqID,int N,int D,float *x,float16_t *s,int16_t *q);

// Logical FP32 input x[D][N]: x[row*row_stride + col*col_stride].
// Strides are in float elements. Supported views have either col_stride=1
// with row_stride>=N, or row_stride=1 with col_stride>=D (transposed view).
// Writes INT16 values and BF16 scales, group 32, in the target weight layout.

extern void kernel_llm_quantize_reorder_strided(
                                int reqID,
                                int N,
                                int D,
                                const float *x,
                                float16_t *s,
                                int16_t *q,
                                int row_stride,
                                int col_stride);

extern void kernel_llm_token_embedding_exe(int reqId,int N,int _GS,
                                    const int8_t *weight,
                                    const float16_t *scales,
                                    float16_t *output);
#ifdef __cplusplus
}
#endif
#endif // ZTA_SIM
#endif // _TARGET_KERNELS_LLM_M_H_
