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

// --------------------------------------------------------------------------
// Reference-to-target source map
// This file: SW/apps/llm/reference/llm_ref.c.
// Each reference function below identifies its accelerated kernel and source.
// Paths are repository-relative; from this file, ../kernels/ reaches the modules.
// llm.m/vlm.m implement MCORE scheduling/FPU work; llm.p/vlm.p contain PCORE
// integer workers. PCORE dependencies are listed where applicable.
// Mappings refer to the supplied source versions, using symbols rather than
// line numbers so references remain useful after comments/formatting change.
//
// Counterpart means the same logical operation, not necessarily identical
// buffer layout, rounding, padding, signature or supported dimensions. Notable
// differences are called out locally. The BF16 top-K entry matches the
// accelerated API. The older FP32 entry remains a stub.
// TENSOR_IS_REORDER affects the Q4/Q8 single-vector matrix references only.
// Multi-token linear and strided attention use row-major weights and scales.
// --------------------------------------------------------------------------

#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "../../../../SW/base/types.h"
#include "../../../../SW/base/util.h"
#include "../../../../SW/base/tensor.h"
#include "../kernels/llm_p.h"
#include "llm_ref.h"

// Accelerated counterpart: kernel_llm_done in kernels/llm.m.
// All reference calls finish synchronously, so there is no work to drain.
void kernel_ref_llm_done(void) {
}

#define WDIM 6 // Number of dimensions of weight tensor

// The PC generator exports row-major weights. TENSOR_IS_REORDER is reserved
// for tests that explicitly emulate PCORE address mapping on packed weights.
#if defined(ZTA_SIM) && defined(TENSOR_IS_REORDER)
#error "ZTA_SIM requires row-major weights from generate_zuf.py --target sim_pc"
#endif

#ifdef TENSOR_IS_REORDER
// --------------------------------------------------------------------------
// WV -- reference utility
// Local Q4 weight-index helper, not an accelerated kernel entry point.
// Used by kernel_ref_llm_matmul_q4_exe to emulate the packed layout consumed
// by kernel_llm_matmul_q4_exe in SW/apps/llm/kernels/llm.m.
// Enabled under TENSOR_IS_REORDER; otherwise WV is an identity macro.
// --------------------------------------------------------------------------
inline uint32_t WV(uint32_t xx,uint32_t *e,uint32_t *e2,int *reshape) {
    uint32_t y=0;
    uint32_t x;
    for(uint32_t i=0;i < WDIM;i++) { 
        x = xx / e[i];
        xx -= x * e[i];
        y += x*e2[reshape[i]];
    }
    return y;
}

// --------------------------------------------------------------------------
// WS -- reference utility
// Local Q4 scale-index helper, not an accelerated kernel entry point.
// Maps row-major [output,group] to target [group,output]. Associated target:
// kernel_llm_matmul_q4_exe in SW/apps/llm/kernels/llm.m.
// Enabled under TENSOR_IS_REORDER; otherwise WS is an identity macro.
// --------------------------------------------------------------------------
inline uint32_t WS(uint32_t xx,uint32_t N2,uint32_t D) {
    return ((xx/(N2))+(xx%(N2))*D);
}
#else
#define WV(a,b,c,d)  (a)
#define WS(a,b,c)  (a)
#endif

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_matmul_q4_exe
// Accelerated counterpart: kernel_llm_matmul_q4_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Single-vector matrix product: INT16 activations, packed signed INT4 weights; BF16 output.
// PCORE: llm::matmul_begin, llm::matmul, llm::matmul_end
// in SW/apps/llm/kernels/llm.p.
// WV/WS optionally translate the reference weight/scale indices when
// TENSOR_IS_REORDER is defined; otherwise use the reference layout.
// --------------------------------------------------------------------------
void kernel_ref_llm_matmul_q4_exe(
   int _req_id,
   int N, // Dimension of _x and _w
   int D, // Result dimension _y
   int GS, // Quantized group
   int16_t *x_v, // x value vector with dimention Nx1
   float16_t *x_s, // x scaling vector with dimension (N/QS)x1
   uint8_t *w_v, // w value vector with dimension DxN
   float16_t *w_s, // w scaling vector with dimension Dx(N/QS)
   float16_t *result
) {
    uint32_t b;
    int32_t sum;
    uint8_t hi,lo;
    float r,sumf;
    int N2=N/GS_DEFAULT;
    uint32_t sz[WDIM],sz2[WDIM];
    int d[WDIM] = {D/VECTOR_WIDTH,VECTOR_WIDTH,N/GS_DEFAULT,GS_DEFAULT/LLM_GS/2,2,LLM_GS/2};
    int reshape[WDIM] = {2,5,1,0,3,4}; // tensor index mapping from original->new: 0->2;1->5;2->1;3->0;4->3;5->4
    int reshape_inv[WDIM]; // tensor index mapping from new to original
    assert(GS==GS_DEFAULT);

    for(int i=0;i < WDIM;i++)
        reshape_inv[reshape[i]] = i;
    for(int i=0;i < WDIM;i++) {
        sz[i] = 1;
        sz2[i] = 1;
        for(int j=i+1;j < WDIM;j++) {
            sz[i] *= d[j];
            sz2[i] *= d[reshape_inv[j]];
        }
    }

    for(uint32_t i=0;i < D;i++) {
        r = 0.0;
        for(uint32_t j=0,b=0;j < N;j += GS_DEFAULT,b++) {
            sum = 0;
            for(uint32_t k=0;k < GS_DEFAULT;k+=2) {
                hi = (w_v[WV(i*N/2+(j+k)/2,sz,sz2,reshape)] >> 4) & 0x0F;
                hi = (hi & 0x8)?(hi|0xF0):hi;
                lo = (w_v[WV(i*N/2+(j+k)/2,sz,sz2,reshape)] & 0x0F);
                lo = (lo & 0x8)?(lo|0xF0):lo;
                sum += ((int32_t)((int8_t)lo))*((int32_t)((int16_t)x_v[j+k]));
                sum += ((int32_t)((int8_t)hi))*((int32_t)((int16_t)x_v[j+k+1]));
            }
            sumf = (float)sum;
            r += BF2F(x_s[b])*(FP16_2_F(w_s[WS(i*N2+b,N2,D)])*(float)sumf);
        }
        result[i] = F2BF(r);
    }
}

#ifdef TENSOR_IS_REORDER
// --------------------------------------------------------------------------
// WV2 -- reference utility
// Local Q8 weight-index helper for kernel_ref_llm_matmul_q8_exe.
// Associated target: kernel_llm_matmul_q8_exe in SW/apps/llm/kernels/llm.m.
// Enabled under TENSOR_IS_REORDER; otherwise WV2 is an identity macro.
// --------------------------------------------------------------------------
inline uint32_t WV2(uint32_t xx,uint32_t *e,uint32_t *e2,int *reshape) {
    uint32_t y=0;
    uint32_t x;
    for(uint32_t i=0;i < WDIM;i++) { 
        x = xx / e[i];
        xx -= x * e[i];
        y += x*e2[reshape[i]];
    }
    return y;
}

// --------------------------------------------------------------------------
// WS2 -- reference utility
// Local Q8 scale-index helper: [output,group] -> [group,output].
// Associated target: kernel_llm_matmul_q8_exe in SW/apps/llm/kernels/llm.m.
// Enabled under TENSOR_IS_REORDER; otherwise WS2 is an identity macro.
// --------------------------------------------------------------------------
inline uint32_t WS2(uint32_t xx,uint32_t N2,uint32_t D) {
    return ((xx/(N2))+(xx%(N2))*D);
}
#else
#define WV2(a,b,c,d)  (a)
#define WS2(a,b,c)  (a)
#endif


// --------------------------------------------------------------------------
// _WV2_ -- reference utility
// Always-available weight-index permutation helper, not a kernel entry point.
// Same coordinate remapping as WV2, independent of TENSOR_IS_REORDER.
// No call site in this file; associated Q8 target is kernel_llm_matmul_q8_exe
// in SW/apps/llm/kernels/llm.m.
// --------------------------------------------------------------------------
inline uint32_t _WV2_(uint32_t xx,uint32_t *e,uint32_t *e2,int *reshape) {
    uint32_t y=0;
    uint32_t x;
    for(uint32_t i=0;i < WDIM;i++) { 
        x = xx / e[i];
        xx -= x * e[i];
        y += x*e2[reshape[i]];
    }
    return y;
}

// --------------------------------------------------------------------------
// _WS2_ -- reference utility
// Always-available scale-index permutation helper, not a kernel entry point.
// Same [output,group] -> [group,output] mapping as WS2; no call site here.
// Associated Q8 target: kernel_llm_matmul_q8_exe in SW/apps/llm/kernels/llm.m.
// --------------------------------------------------------------------------
inline uint32_t _WS2_(uint32_t xx,uint32_t N2,uint32_t D) {
    return ((xx/(N2))+(xx%(N2))*D);
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_matmul_q8_exe
// Accelerated counterpart: kernel_llm_matmul_q8_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Single-vector matrix product: INT16 activations, signed INT8 weights; BF16 output.
// PCORE: llm_q8::matmul_begin, llm_q8::matmul, llm_q8::matmul_end
// in SW/apps/llm/kernels/llm.p.
// WV2/WS2 optionally translate weight/scale indices under TENSOR_IS_REORDER.
// --------------------------------------------------------------------------
void kernel_ref_llm_matmul_q8_exe(
   int _req_id,
   int N, // Dimension of _x and _w
   int D, // Result dimension _y
   int GS, // Quantized group
   int16_t *x_v, // x value vector with dimention Nx1
   float16_t *x_s, // x scaling vector with dimension (N/QS)x1
   uint8_t *w_v, // w value vector with dimension DxN
   float16_t *w_s, // w scaling vector with dimension Dx(N/QS)
   float16_t *result
) {
    uint32_t b;
    int32_t sum;
    uint8_t hi,lo;
    float r,sumf;
    int N2=N/GS_DEFAULT;
    uint32_t sz[WDIM],sz2[WDIM];
    int d[WDIM] = {D/VECTOR_WIDTH,VECTOR_WIDTH,N/GS_DEFAULT,GS_DEFAULT/LLM_GS,1,LLM_GS};
    int reshape[WDIM] = {2,5,1,0,3,4}; // tensor index mapping from original->new: 0->2;1->5;2->1;3->0;4->3;5->4
    int reshape_inv[WDIM]; // tensor index mapping from new to original
    assert(GS==GS_DEFAULT);

    for(int i=0;i < WDIM;i++)
        reshape_inv[reshape[i]] = i;
    for(int i=0;i < WDIM;i++) {
        sz[i] = 1;
        sz2[i] = 1;
        for(int j=i+1;j < WDIM;j++) {
            sz[i] *= d[j];
            sz2[i] *= d[reshape_inv[j]];
        }
    }

    for(uint32_t i=0;i < D;i++) {
        r = 0.0;
        for(uint32_t j=0,b=0;j < N;j += GS_DEFAULT,b++) {
            sum = 0;
            for(uint32_t k=0;k < GS_DEFAULT;k+=2) {
                lo = w_v[WV2(i*N+(j+k),sz,sz2,reshape)];
                hi = w_v[WV2(i*N+(j+k+1),sz,sz2,reshape)];
                sum += ((int32_t)((int8_t)lo))*((int32_t)((int16_t)x_v[j+k]));
                sum += ((int32_t)((int8_t)hi))*((int32_t)((int16_t)x_v[j+k+1]));
            }
            sumf = (float)sum;
//            sumf = sum;
            r += BF2F(x_s[b])*FP16_2_F(w_s[WS2(i*N2+b,N2,D)])*sumf;
        }
        result[i] = F2BF(r);
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_quantize_exe
// Accelerated counterpart: kernel_llm_quantize_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Activation quantization: FP32/BF16 -> INT16 values plus BF16 group scales.
// No PCORE arithmetic worker: target uses FPU maximum, reciprocal and conversion.
// Reference explicitly zeros all-zero groups and uses host division/casts;
// the supplied target has different reciprocal/tail handling. Not bit-exact.
// --------------------------------------------------------------------------
void kernel_ref_llm_quantize_exe(int reqId,int N,void *x,TensorDataType xfmt,float16_t *s,int16_t *q) {
    int num_groups = N / GS_DEFAULT;
    float Q_MAX;
    float s_reciprocal;
//    float Q_MAX = 127.0f;

    assert(xfmt==TensorDataTypeBFLOAT || xfmt==TensorDataTypeFloat32);
    //Q_MAX = 2047.0f;
    Q_MAX = 8191.0f;
//    Q_MAX = 16383.0f;

    for (int group = 0; group < num_groups; group++) {
        float wmax = 0.0;
        for (int i = 0; i < GS_DEFAULT; i++) {
            float val;
            if(xfmt==TensorDataTypeBFLOAT)
                val = fabs(BF2F(((float16_t *)x)[group * GS_DEFAULT + i]));
            else
                val = fabsf(((float *)x)[group * GS_DEFAULT + i]);
            if (val > wmax) {
                wmax = val;
            }
        }

        // calculate and write the scaling factor
        // Avoid 0 * infinity and an undefined float-to-int conversion.
        if (wmax == 0.0f) {
            s[group] = F2BF(0.0f);
            for (int i = 0; i < GS_DEFAULT; ++i)
                q[group * GS_DEFAULT + i] = 0;
            continue;
        }
        float scale = wmax / Q_MAX;
        s[group] = F2BF(scale);
        s_reciprocal = 1.0 / BF2F(s[group]);

        // calculate and write the quantized values
        for (int i = 0; i < GS_DEFAULT; i++) {
            float quant_value;
            if(xfmt==TensorDataTypeBFLOAT) {
                quant_value = BF2F(((float16_t *)x)[group * GS_DEFAULT + i]) * s_reciprocal;
            } else {
                quant_value = ((float *)x)[group * GS_DEFAULT + i] * s_reciprocal;
            }
            int quantized = (int)(quant_value); 
            q[group * GS_DEFAULT + i] = (int16_t)quantized;
        }
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_quantize_reorder_strided
// Accelerated counterpart: kernel_llm_quantize_reorder_strided in kernels/vlm.m
// Read a D-by-N FP32 view, with both strides measured in floats. The K view
// walks channels within a token. The transposed V view walks tokens within
// a channel. Gather one group at a time so both views use the same quantizer.
// Store q[D][N] and BF16 scales[D][N/GS_DEFAULT] in CPU row-major order.
// --------------------------------------------------------------------------
void kernel_ref_llm_quantize_reorder_strided(int reqId,int N,int D,const float *x,
                                            float16_t *s,int16_t *q,int rowStride,int colStride) {
    assert(N % GS_DEFAULT == 0);
    float group[GS_DEFAULT];
    for (int row = 0; row < D; ++row) {
        for (int col = 0; col < N; col += GS_DEFAULT) {
            for (int i = 0; i < GS_DEFAULT; ++i)
                group[i] = x[row * rowStride + (col + i) * colStride];
            const int offset = row * N + col;
            kernel_ref_llm_quantize_exe(reqId,GS_DEFAULT,group,TensorDataTypeFloat32,
                                        s + offset / GS_DEFAULT,q + offset);
        }
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_rms_exe
// Accelerated counterpart: kernel_llm_rms_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: RMS normalization: FP16/BF16 input, FP32 norm weights, BF16 output.
// Target inverse square root is implemented by invsqrt() in llm.m.
// --------------------------------------------------------------------------
void kernel_ref_llm_rms_exe(int reqId,int N,float N_reciprocal,float16_t *x,bool x_is_fp16,float16_t *o,float *w) {
    // calculate sum of squares
    float ss = 0.0f;
    float f;

    for (int j = 0; j < N; j++) {
        if(x_is_fp16)
            ss += FP16_2_F(x[j]) * FP16_2_F(x[j]);
        else
            ss += BF2F(x[j]) * BF2F(x[j]);
    }
    ss /= N;
    ss += 1e-5f;
    ss = 1.0f / sqrtf(ss);
    // normalize and scale
    for (int j = 0; j < N; j++) {
        if(x_is_fp16)
            f = w[j] * (ss * FP16_2_F(x[j]));
        else
            f = w[j] * (ss * BF2F(x[j]));
        o[j] = F2BF(f);
    }
}

//--------------------------------------------------------------------------
// LayerNorm revision 2: token loop is INSIDE the kernel.
// x[tokens][N], o[tokens][N], w[N] (gamma), b[N] (beta) are all FP32.
// N_reciprocal must be 1.0f/N. Pass epsilon from the vision model.
// Each token has its own mean and variance; w and b are shared across tokens.
// o[t][j] = (x[t][j]-mean[t]) / sqrt(variance[t]+epsilon) * w[j] + b[j].
// Reference: kernel_ref_llm_layer_norm_exe
// Accelerated counterpart: kernel_llm_layer_norm_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Per-token FP32 LayerNorm with gamma, beta and model-supplied epsilon.
// Target inverse square root is implemented by invsqrt() in llm.m.
// --------------------------------------------------------------------------
void kernel_ref_llm_layer_norm_exe(int reqId,int tokens,int N,float N_reciprocal,
                                 const float *x,float *o,const float *w,
                                 const float *b,float epsilon) {
    // CHANGE FROM RMS: x and o are FP32 pointers. There is no x_is_fp16
    // flag, FP16_2_F/BF2F input conversion, or BF16 output conversion.
    (void)reqId; // Synchronous reference, like kernel_ref_llm_rms_exe.
    assert(tokens > 0 && N > 0 && N_reciprocal > 0.0f && epsilon > 0.0f);
    assert(x != NULL && o != NULL && w != NULL && b != NULL);

    // CHANGE FROM RMS: process all tokens here, instead of one vector.
    // The caller supplies contiguous [tokens][N] input and output buffers.
    for (int t = 0; t < tokens; t++) {
        const float *x_row = x + (size_t)t * N;
        float *o_row = o + (size_t)t * N;
        // Reset reductions for EACH token; never normalize across tokens.
        float mean = 0.0f;
        float ss = 0.0f;
        float f;

        // CHANGE FROM RMS: an extra reduction calculates the mean first.
        // Use the supplied reciprocal for averages (1/N), avoiding division.
        for (int j = 0; j < N; j++) {
            mean += x_row[j];
        }
        mean *= N_reciprocal;

        // CHANGE FROM RMS: sum (x-mean)^2 instead of x^2. Dividing by N
        // gives population variance, not sample variance (do not use N-1).
        for (int j = 0; j < N; j++) {
            f = x_row[j] - mean;
            ss += f * f;
        }
        ss *= N_reciprocal;
        // CHANGE FROM RMS: epsilon is supplied by the vision model, rather
        // than using the LLM RMSNorm kernel's hardcoded 1e-5f.
        ss += epsilon;
        ss = 1.0f / sqrtf(ss); // Same reciprocal-square-root operation as RMS.

        // Normalize and scale, following the structure of the RMS kernel.
        for (int j = 0; j < N; j++) {
            // CHANGE FROM RMS: center the input, then add learned bias b[j].
            f = w[j] * (ss * (x_row[j] - mean)) + b[j];
            o_row[j] = f; // CHANGE FROM RMS: keep FP32; do not call F2BF().
        }
    }
}

// --------------------------------------------------------------------------
// vision_fp16_to_f32 -- reference utility
// Local IEEE FP16 decoder used by token embedding and INT8 linear references.
// Not a separately exported kernel. Target counterparts use the FP16 input
// path or embedding_fp16_to_f32_bits in SW/apps/llm/kernels/llm.m.
// Do not confuse this conversion with BF16 decoding.
// --------------------------------------------------------------------------
static float vision_fp16_to_f32(float16_t half) {
    uint32_t h = (uint16_t)half;
    uint32_t sign = (h & 0x8000u) << 16;
    uint32_t exponent = (h >> 10) & 31u;
    uint32_t mantissa = h & 1023u;
    uint32_t bits;
    float value;
    if (exponent == 0) {
        value = ldexpf((float)mantissa, -24);
        return (h & 0x8000u) ? -value : value;
    }
    bits = sign | ((exponent == 31 ? 255u : exponent + 112u) << 23) | (mantissa << 13);
    memcpy(&value, &bits, sizeof(value));
    return value;
}

// --------------------------------------------------------------------------
// embedding_f32_to_fp16 -- reference utility
// Local FP32 -> IEEE FP16 nearest/ties-even encoder for token embedding.
// Associated target helper: embedding_f32_bits_to_fp16 in
// SW/apps/llm/kernels/llm.m; called by kernel_llm_token_embedding_exe.
// --------------------------------------------------------------------------
static float16_t embedding_f32_to_fp16(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t exponent = (bits >> 23) & 0xffu;
    uint32_t mantissa = bits & 0x7fffffu;
    if (exponent == 255u)
        return (float16_t)(sign | 0x7c00u | (mantissa ? 0x200u : 0u));
    int half_exponent = (int)exponent - 127 + 15;
    if (half_exponent >= 31) return (float16_t)(sign | 0x7c00u);
    if (half_exponent <= 0) {
        if (half_exponent < -10) return (float16_t)sign;
        mantissa |= 0x800000u;
        const int shift = 14 - half_exponent;
        uint32_t rounded = mantissa >> shift;
        const uint32_t remainder = mantissa & ((1u << shift) - 1u);
        const uint32_t halfway = 1u << (shift - 1);
        rounded += remainder > halfway || (remainder == halfway && (rounded & 1u));
        return (float16_t)(sign | rounded);
    }
    uint32_t rounded = ((uint32_t)half_exponent << 10) | (mantissa >> 13);
    const uint32_t remainder = mantissa & 0x1fffu;
    rounded += remainder > 0x1000u || (remainder == 0x1000u && (rounded & 1u));
    return (float16_t)(sign | rounded);
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_token_embedding_exe
// Accelerated counterpart: kernel_llm_token_embedding_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Dequantize one selected INT8 token row with IEEE FP16 block32 scales/output.
// gs is present in this reference signature but unused; grouping is fixed at 32.
// The target checks GS==GS_DEFAULT and uses the same logical dequantization.
// Reference FP16 helpers are defined below/above in this file; target bit-format
// helpers are embedding_fp16_to_f32_bits and embedding_f32_bits_to_fp16 in llm.m.
// --------------------------------------------------------------------------
void kernel_ref_llm_token_embedding_exe(int reqId,int N,int gs,
                                       const int8_t *weight,
                                       const float16_t *scales,
                                       float16_t *output) {
    assert(N > 0 && N % 32 == 0 && weight && scales && output);
    (void)reqId;
    for (int g = 0; g < N / 32; ++g) {
        const float scale = vision_fp16_to_f32(scales[g]);
        for (int k = 0; k < 32; ++k) {
            const int i = g * 32 + k;
            output[i] = embedding_f32_to_fp16((float)weight[i] * scale);
        }
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_linear_exe
// Accelerated counterpart: kernel_llm_linear_exe
// Definition: SW/apps/llm/kernels/vlm.m
// Purpose: Multi-token linear layer: INT16/BF16 activations, INT8/FP16 weights, FP32 output.
// PCORE: linear_q8::matmul_begin, linear_q8::matmul, linear_q8::matmul_end
// in SW/apps/llm/kernels/vlm.p.
// Reference weights/scales are row-major [output,input]/[output,input/32].
// Target requires packed reordered weights and group-major scales. The reference
// accumulates scaled products per element; target scales INT32 group dots.
// --------------------------------------------------------------------------
void kernel_ref_llm_linear_exe(
    int req_id,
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
    float scale)
{
    const int block_size = 32;
    assert(tokens >= 0 && input > 0 && output > 0);
    assert(input % block_size == 0 && _GS == block_size);
    (void)req_id;

    const int groups = input / block_size;

    for (int t = 0; t < tokens; ++t) {
        const int16_t* xv = x_v + (size_t)t * input;
        const float16_t* xs = x_s + (size_t)t * groups;

        for (int o = 0; o < output; ++o) {
            const int8_t* wv = w_v + (size_t)o * input;
            const float16_t* ws = w_s + (size_t)o * groups;

            float sum = bias ? bias[o] : 0.0f;

            for (int g = 0; g < groups; ++g) {
                const float input_scale = BF2F(xs[g]);

                const float weight_scale = vision_fp16_to_f32(ws[g]);

                const int start = g * block_size;

                for (int k = 0; k < block_size; ++k) {
                    const int i = start + k;

                    const float xf = (float)(xv[i]) * input_scale;
                    const float wf = (float)(wv[i]) * weight_scale;

                    sum += xf * wf;
                }
            }

            y[(size_t)t * output + o] = sum*scale;
        }
    }
}

//-----------------------------------------------------------------
// Reference kernel function
// Perform dot product y[0:K=1]=SUM(x1[0:N-1]*x2[0:K-1][0:N-1]);
// Computint clock = (N+N)*K + K = 2*N*K + K
// Mem = N+N*K
// Reference: kernel_ref_llm_linear_i16_exe
// Accelerated counterpart: kernel_llm_linear_i16_exe
// Definition: SW/apps/llm/kernels/vlm.m
// Purpose: Multi-token linear/attention matrix product: INT16/BF16 operands, FP32 output.
// Also models the contiguous case of kernel_llm_linear_i16_strided_exe
// in SW/apps/llm/kernels/vlm.m (input_stride=input, output_stride=output).
// PCORE: linear_i16::matmul_begin/matmul/matmul_end and the matmul_qk variants
// in SW/apps/llm/kernels/vlm.p.
// Reference weights/scales are row-major; target uses reordered weights and
// group-major scales. This reference uses block 32 and does not use _GS.
// --------------------------------------------------------------------------
void kernel_ref_llm_linear_i16_exe(
    int req_id,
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
    float scale)
{
    const int block_size = 32;
    assert(tokens >= 0 && input > 0 && output > 0);
    assert(input % block_size == 0);

    const int groups = input / block_size;

    for (int t = 0; t < tokens; ++t) {
        const int16_t* xv = x_v + t * input;
        const float16_t* xs = x_s + t * groups;

        for (int o = 0; o < output; ++o) {
            const int16_t* wv = w_v + o * input;
            const float16_t* ws = w_s + o * groups;

            float sum = bias ? bias[o] : 0.0f;

            for (int g = 0; g < groups; ++g) {
                const float input_scale = BF2F(xs[g]);

                const float weight_scale = BF2F(ws[g]);

                const int start = g * block_size;

                for (int k = 0; k < block_size; ++k) {
                    const int i = start + k;

                    const float xf = (float)(xv[i]) * input_scale;
                    const float wf = (float)(wv[i]) * weight_scale;

                    sum += xf * wf;
                }
            }

            y[t * output + o] = sum*scale;
        }
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_linear_i16_strided_exe
// Accelerated counterpart: kernel_llm_linear_i16_strided_exe in kernels/vlm.m
// Process one token at a time to read or write a single attention head inside
// a wider tensor. Each group of gs INT16 activations has one BF16 scale.
// The weight matrix is shared by all tokens.
// --------------------------------------------------------------------------
void kernel_ref_llm_linear_i16_strided_exe(int reqId,int tokens,int N,int D,int gs,
                                          int16_t *x,float16_t *xs,int16_t *w,float16_t *ws,
                                          float *y,float *bias,float scale,int inputStride,int outputStride) {
    assert(gs == GS_DEFAULT && inputStride >= N && inputStride % gs == 0 && outputStride >= D);
    for (int i = 0; i < tokens; ++i)
        kernel_ref_llm_linear_i16_exe(reqId,1,N,D,gs,x + i * inputStride,xs + i * (inputStride / gs),
                                      w,ws,y + i * outputStride,bias,scale);
}

//-----------------------------------------------------------------
// Reference kernel function
// Perform dot product y[0:K=1]=SUM(x1[0:N-1]*x2[0:K-1][0:N-1]);
// Computint clock = (N+N)*K + K = 2*N*K + K
// Mem = N+N*K
// Reference: kernel_ref_llm_dot_product_exe
// Accelerated counterpart: kernel_llm_dot_product_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Attention scores: y[k]=scale*SUM(i=0..N-1) x1[i]*x2[k*x2_dim+i].
// Target math is issued by the MCORE/FPU implementation in the file above.
// --------------------------------------------------------------------------
void kernel_ref_llm_dot_product_exe(int reqId,int N,int K,float16_t *x1,float16_t *_x2,int _x2_dim,float16_t *_y,float scale) {
    float sum;
    for(int i=0;i < K;i++) {
        sum = 0;
        for(int j=0;j < N;j++) {
            sum += BF2F(x1[j])*BF2F(_x2[i*_x2_dim+j]);
        }
        _y[i] = F2BF(sum*scale);
    }
}

//-----------------------------------------------------------------
// Reference kernel function
// Perform dot product y[0:N-1]=SUM(x1[0:K-1]*x2[0:K-1][0:N-1])
// This is similar to kernel_llm_dot_product execept we take the dot
// product to the transpose of x2
// Reference: kernel_ref_llm_dot_product2_exe
// Accelerated counterpart: kernel_llm_dot_product2_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Attention values: y[n]=SUM(k=0..K-1) x1[k]*x2[k*x2_dim+n].
// Target uses llm_dotproduct::x storage in SW/apps/llm/kernels/llm.p
// for transfer-based transposition; the FPU performs the dot products.
// The reference loops over exactly _K terms; target rounds reduction tiles.
// --------------------------------------------------------------------------
void kernel_ref_llm_dot_product2_exe(int reqId,int N,int _K,float16_t *x1,float16_t *x2,int x2_dim,float16_t *_y) {
    float sum;
    for(int i=0;i < N;i++) {
        sum = 0;
        for(int j=0;j < _K;j++) {
            sum += BF2F(x1[j])*BF2F(x2[j*x2_dim+i]);
        }
        _y[i] = F2BF(sum);
    } 
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_rope_exe
// Accelerated counterpart: kernel_llm_rope_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Rotate adjacent BF16 pairs using supplied FP32 cosine/sine coefficients.
// Target math is issued by the MCORE/FPU implementation in the file above.
// --------------------------------------------------------------------------
void kernel_ref_llm_rope_exe(
   int reqId,
   int N, // dimension
   float *fcr, // dimension N
   float *fci, // dimension N
   float16_t *v, // dimension 2N
   float16_t *y
) {
    float v0,v1,y0,y1;
    for (int i = 0; i < N; i++) {
        v0 = BF2F(v[2*i]);
        v1 = BF2F(v[2*i+1]);
        y0 = v0 * fcr[i] - v1 * fci[i];
        y1 = v0 * fci[i] + v1 * fcr[i];
        y[2*i] = F2BF(y0);
        y[2*i+1] = F2BF(y1);
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_cosine_exe
// Accelerated counterpart: kernel_llm_cosine_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Elementwise FP32 cosine: y[i]=cos(scale*x[i]).
// Reference uses host cos(); target uses range reduction and a polynomial.
// --------------------------------------------------------------------------
void kernel_ref_llm_cosine_exe(int reqId,int N,float *x,float scale,float *y) {
    for(int i=0;i < N;i++) {
        y[i] = cos(x[i]*scale);
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_sine_exe
// Accelerated counterpart: kernel_llm_sine_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Elementwise FP32 sine: y[i]=sin(scale*x[i]).
// Reference uses host sin(); target uses range reduction and a polynomial.
// --------------------------------------------------------------------------
void kernel_ref_llm_sine_exe(int reqId,int N,float *x,float scale,float *y) {
    for(int i=0;i < N;i++) {
        y[i] = sin(x[i]*scale);
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_residual_exe
// Accelerated counterpart: kernel_llm_residual_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Residual addition: FP16/BF16 x plus BF16 xb, with BF16 output.
// Target math is issued by the MCORE/FPU implementation in the file above.
// --------------------------------------------------------------------------
void kernel_ref_llm_residual_exe(
   int reqId,
   int N,
   float16_t *x,
   bool x_is_fp16,
   float16_t *y,
   float16_t *xb
   )
{
    float f;
    for (int i = 0; i < N; i++) {
        if(x_is_fp16)
            f = FP16_2_F(x[i]) + BF2F(xb[i]);
        else
            f = BF2F(x[i]) + BF2F(xb[i]);
        y[i] = F2BF(f);
    }
}

//-------------------------------------------------------------------
// FP32 residual addition: y[i] = x[i] + xb[i], for i = 0..N-1.
// N is the total number of contiguous FP32 elements across all tokens.
// y may equal x or xb for in-place addition; otherwise no partial overlap.
// No allocation, datatype conversion, or quantization is performed.
// Reference: kernel_ref_llm_f32_residual_exe
// Accelerated counterpart: kernel_llm_f32_residual_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Elementwise FP32 residual addition: y[i]=x[i]+xb[i].
// Target math is issued by the MCORE/FPU implementation in the file above.
// --------------------------------------------------------------------------
void kernel_ref_llm_f32_residual_exe(int reqId,int N,const float *x,float *y,const float *xb) {
    (void)reqId;
    assert(N >= 0 && (N == 0 || (x != NULL && y != NULL && xb != NULL)));
    for (int i = 0; i < N; i++) {
        y[i] = x[i] + xb[i];
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_SwiGLU_exe
// Accelerated counterpart: kernel_llm_SwiGLU_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: In-place BF16 SwiGLU: hb[i]=SiLU(hb[i])*hb2[i].
// Reference uses expf()/division; target uses exponent()/reciprocal() helpers.
// --------------------------------------------------------------------------
void kernel_ref_llm_SwiGLU_exe(int reqId,float16_t *hb,float16_t *hb2,int N) {
    // SwiGLU non-linearity
    for (int i = 0; i < N; i++) {
        float val = BF2F(hb[i]);
        // silu(x)=x*σ(x), where σ(x) is the logistic sigmoid
        val *= (1.0f / (1.0f + expf(-val)));
        // elementwise multiply with w3(x)
        val *= BF2F(hb2[i]);
        hb[i] = F2BF(val);
    }
}

//-------------------------------------------------------------------
// FP32 version of the LLM activation function SwiGLU.
// hb and hb2 contain N contiguous FP32 values.
// Update hb in place: hb[i] = SiLU(hb[i]) * hb2[i].
// hb2 is unchanged when the two buffers are separate. No quantization.
// This is SwiGLU, not the GELU activation used by the vision encoder.
// Reference: kernel_ref_llm_f32_SwiGLU_exe
// Accelerated counterpart: kernel_llm_f32_SwiGLU_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: In-place FP32 SwiGLU: hb[i]=SiLU(hb[i])*hb2[i].
// Reference uses expf()/division; target uses exponent()/reciprocal() helpers.
// --------------------------------------------------------------------------
void kernel_ref_llm_f32_SwiGLU_exe(int reqId,float *hb,float *hb2,int N) {
    (void)reqId;
    assert(N >= 0 && (N == 0 || (hb != NULL && hb2 != NULL)));
    for (int i = 0; i < N; i++) {
        float val = hb[i];
        // SiLU(x) = x * sigmoid(x).
        val *= (1.0f / (1.0f + expf(-val)));
        hb[i] = val * hb2[i];
    }
}

//------------------------------------------------------------------------
// FP32 GELU for the SigLIP vision encoder, using its tanh approximation.
// x contains N contiguous FP32 values and is updated in place.
// N is the total element count (tokens * FFN width for vision).
// This preserves the original GELU calculation from test2.cpp.
// Reference: kernel_ref_llm_f32_gelu_exe
// Accelerated counterpart: kernel_llm_f32_gelu_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: In-place FP32 tanh-approximation GELU for vision FFN activations.
// Reference uses tanhf(); target uses equivalent exp/reciprocal arithmetic.
// --------------------------------------------------------------------------
void kernel_ref_llm_f32_gelu_exe(float *x,int N) {
    assert(N >= 0 && (N == 0 || x != NULL));
    for (int i = 0; i < N; i++) {
        float v = x[i];
        x[i] = 0.5f * v * (1.0f + tanhf(0.7978845608028654f *
                                      (v + 0.044715f * v * v * v)));
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_softmax_exe
// Accelerated counterpart: kernel_llm_softmax_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: In-place BF16 softmax using FP32 exponentials and normalization.
// Reference uses expf()/division; target uses FPU approximations and padding.
// --------------------------------------------------------------------------
void kernel_ref_llm_softmax_exe(float16_t *x,int N) {
    float* _x;

    _x = (float *)malloc(sizeof(float) * N);
    // find max value (for numerical stability)
    float max_val = BF2F(x[0]);

    for (int i = 1; i < N; i++) {
        if (BF2F(x[i]) > max_val) {
            max_val = BF2F(x[i]);
        }
    }
    // exp and sum
    float sum = 0.0f;
    for (int i = 0; i < N; i++) {
        _x[i] = expf(BF2F(x[i]) - max_val);
        sum += _x[i];
    }
    // normalize
    for (int i = 0; i < N; i++) {
        x[i] = F2BF(_x[i]/sum);
    }
    free(_x);
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_f32_softmax_exe
// Accelerated counterpart: kernel_llm_f32_softmax_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: In-place FP32 stable softmax over one row.
// Reference uses expf()/division; target keeps its row in SCRATCH.
// Target asserts N<=1024 and N%4==0; reference does not impose those limits.
// --------------------------------------------------------------------------
void kernel_ref_llm_f32_softmax_exe(float *x,int N) {

    // N > 0; x and y contain float32 values. In-place operation (x == y) is supported.
    // find max value (for numerical stability)
    float max_val = x[0];

    for (int i = 1; i < N; i++) {
        if (x[i] > max_val) {
            max_val = x[i];
        }
    }
    // exp and sum
    float sum = 0.0f;
    for (int i = 0; i < N; i++) {
        x[i] = expf(x[i] - max_val);
        sum += x[i];
    }
    // normalize
    for (int i = 0; i < N; i++) {
        x[i] = x[i]/sum;
    }
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_find_max
// Accelerated counterpart: kernel_llm_find_max
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Greedy selection: return the index of the largest BF16 value.
// Target math is issued by the MCORE/FPU implementation in the file above.
// --------------------------------------------------------------------------
int kernel_ref_llm_find_max(float16_t *x,uint32_t N) {
    int max = 0;

    for(int i=1;i < N;i++) {
        if(BF2F(x[i]) > BF2F(x[max]))
            max = i;
    }
    return max;
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_find_k_max
// Accelerated counterpart: kernel_llm_find_k_max
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: Intended top-K selection; this reference is a stub, NOT an implementation.
// STATUS: returns 0 immediately; top/topp are not populated.
// SIGNATURE DIFFERENCE: reference topp is float* (FP32); target topp is
// float16_t* (BF16). It is not a functional drop-in replacement.
// --------------------------------------------------------------------------
int kernel_ref_llm_find_k_max(float16_t* x, uint32_t _N, int K, float scale,int* top, float* topp) {

    return 0;
}

// --------------------------------------------------------------------------
// Reference: kernel_ref_llm_find_k_max_bf16
// Accelerated counterpart: kernel_llm_find_k_max in kernels/llm.m
// Keep the K largest scaled scores in descending BF16 order. Insert after
// equal scores to retain the earliest input indices when scores tie.
// --------------------------------------------------------------------------
int kernel_ref_llm_find_k_max_bf16(float16_t *x,uint32_t N,int K,float scale,int *top,float16_t *topp) {
    if (K <= 0 || (uint32_t)K > N)
        return -1;
    int count = 0;
    for (uint32_t i = 0; i < N; ++i) {
        const float16_t score = F2BF(BF2F(x[i]) * scale);
        if (count == K && BFCMP(score,topp[K - 1]) <= 0)
            continue;
        if (count < K)
            ++count;
        int j = count - 1;
        while (j > 0 && BFCMP(score,topp[j - 1]) > 0) {
            topp[j] = topp[j - 1];
            top[j] = top[j - 1];
            --j;
        }
        top[j] = (int)i;
        topp[j] = score;
    }
    return 0;
}

// --------------------------------------------------------------------------
// Vision projector from images to vector space
// output[t][o] = weight_scale[o]*sum_i(patch[t][i]*weight[o][i]) + position[t][o]
// Any bias is already folded into position; no separate bias is added here.
// Supports the following parameters:
// Image = 256x256 or 512x512
// Image patch = 16x16
// Vector per image patch=16x16x3=768
// Weight is quantized for 16-bit with F32 scaling
// Reference: kernel_ref_llm_projection_exe
// Accelerated counterpart: kernel_llm_projection_exe
// Definition: SW/apps/llm/kernels/vlm.m
// Purpose: Project planar INT8 RGB patches using INT16 weights and FP32 scales/position.
// PCORE: llm_vision_encoder::start, start2, exe, done
// in SW/apps/llm/kernels/vlm.p.
// Both versions accept square 256/512 images and flatten 16x16 RGB patches.
// Bias/input normalization must already be folded into position/weight_scale.
// --------------------------------------------------------------------------
void kernel_ref_llm_projection_exe(
   int reqId,
   int8_t *image,
   float *output,
   int16_t *weight,
   float *weight_scale,
   float *position,
   int imageWidth,
   int imageHeight)
{
    int kPatch,kChannels;
    int kGridWidth,kGridHeight;
    int kInput,kOutput;
    int8_t *patch;

    // This kernel only supports this projector parameters

    assert(imageWidth == imageHeight && (imageWidth == 256 || imageWidth == 512));
    kPatch = 16;
    kChannels = 3;
    kGridWidth = imageWidth / kPatch;
    kGridHeight = imageHeight / kPatch;
    kInput = kChannels * kPatch * kPatch;
    kOutput = 768;

    patch = (int8_t *)malloc(sizeof(int8_t)*kInput);
    for (int gy = 0; gy < kGridHeight; ++gy) {
        for (int gx = 0; gx < kGridWidth; ++gx) {
            int t = gy * kGridWidth + gx;
            for (int c = 0; c < kChannels; ++c) for (int y = 0; y < kPatch; ++y) {
                for (int x = 0; x < kPatch; ++x) {
                    patch[(c * kPatch + y) * kPatch + x] =
                        image[(c * imageHeight + gy * kPatch + y) * imageWidth + gx * kPatch + x];
                }
            }
            for (int o = 0; o < kOutput; ++o) {
                int16_t* weights = weight + o * kInput;
                // STEP 2: ONE INT32 dot product, then combined weight/input scaling.
                int32_t accumulator = 0;
                for (int i = 0; i < kInput; ++i) {
                    accumulator += (int32_t)patch[i] * (int32_t)weights[i];
                }
                float value = (float)accumulator * weight_scale[o];
                size_t index = t * kOutput + o;
                output[index] = value + position[index];
            }
        }
    }
    free(patch);
}

//------------------------------------------------------------------------
// FP32 pixel shuffle: merge each scale*scale group of neighboring tokens.
// Input:  x[grid][grid][width].
// Output: y[grid/scale][grid/scale][scale][scale][width].
// y[gy][gx][dy][dx][c] = x[gy*scale+dy][gx*scale+dx][c].
// Concatenation order is [dy][dx][channel], matching test2.cpp.
// Both buffers contain grid*grid*width FP32 elements and must not overlap.
// No allocation or arithmetic on the stored values is performed.
// Vision geometry: grid=32, width=768, scale=4; [1024,768] -> [64,12288].
// Reference: kernel_ref_llm_f32_pixel_shuffle_exe
// Accelerated counterpart: kernel_llm_f32_pixel_shuffle_exe
// Definition: SW/apps/llm/kernels/llm.m
// Purpose: FP32 spatial-to-channel merge; rearranges elements without arithmetic.
// The same target symbol is also defined in SW/apps/llm/kernels/vlm.m
// in the supplied versions. Both implementations implement this reorder.
// No PCORE arithmetic worker; MCORE transfers copy the FP32 elements.
// --------------------------------------------------------------------------
void kernel_ref_llm_f32_pixel_shuffle_exe(int reqId,int grid,int width,int scale,
                                       const float *x,float *y) {
    (void)reqId;
    assert(grid > 0 && width > 0 && scale > 0);
    assert(grid % scale == 0);
    assert(x != NULL && y != NULL && x != y);

    int small = grid / scale;
    size_t merged_width = (size_t)width * scale * scale;
    for (int gy = 0; gy < small; gy++) {
        for (int gx = 0; gx < small; gx++) {
            for (int dy = 0; dy < scale; dy++) {
                for (int dx = 0; dx < scale; dx++) {
                    const float *src = x + (((size_t)gy * scale + dy) * grid +
                                           (size_t)gx * scale + dx) * width;
                    float *dst = y + ((size_t)gy * small + gx) * merged_width +
                                 ((size_t)dy * scale + dx) * width;
                    memcpy(dst, src, (size_t)width * sizeof(float));
                }
            }
        }
    }
}
