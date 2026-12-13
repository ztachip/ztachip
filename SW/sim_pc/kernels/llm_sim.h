#ifndef ZTACHIP_SIM_PC_LLM_KERNELS_H
#define ZTACHIP_SIM_PC_LLM_KERNELS_H

// Included by apps/llm/kernels/llm_m.h only for a ZTA_SIM build.
// Calls resolve directly to llm_ref.c. The shared PC runtime and unrelated
// graph nodes never include these aliases.
#include "../../apps/llm/reference/llm_ref.h"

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

#endif // ZTACHIP_SIM_PC_LLM_KERNELS_H
