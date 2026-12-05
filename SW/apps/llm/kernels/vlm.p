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


#include "../../../base/zta.h" 
#include "llm_p.h"


// --------------------------------------------------------------------------
// PCORE workers for vlm.m: integer dot-product stages only.
// These entry points take no C arguments. The MCORE code loads shared x and
// thread-private w, launches the worker, then gathers the exported results.
// A vint16/vint32 has VECTOR_WIDTH lanes. _share data is shared by threads of
// one core; w and acc are private to a thread. No worker applies floating-point
// scales, bias, position embeddings, activation functions or softmax.
//
// B0(v) extracts signed bits [7:0]; B1(v) extracts signed bits [15:8].
// ACC_LO(a) and ACC_HI(a) export low/high 16-bit halves of each INT32 accumulator.
// Together: bits32=(uint16(HI)<<16)|uint16(LO), interpreted as signed INT32.
// This is bit packing, not quantization or a numeric INT16 cast of the sum.
// The dot-product formulas require values to stay within the accumulator range.
//
// The projector assigns vector lanes to patches; the linear workers assign
// vector lanes to output channels. Their state and lifecycle are detailed below.
// Batch capacities come from llm_p.h; numerical examples below use batch 8.
// --------------------------------------------------------------------------



// --------------------------------------------------------------------------
// llm_vision_encoder state (PATCH_DIM=16, VECTOR_WIDTH=8).
// x[128] stores one color plane: 16 rows * 8 packed pixel pairs. Each vector
// lane is a different patch; every word holds two adjacent signed INT8 pixels.
// w[0:1], w[2:3], w[4:5] hold one 16-element INT16 weight row for three output
// channels. _A/_B/_C accumulate those channels for every patch lane.
// Within an output tile, thread h computes channels h, h+NUM_THREAD_PER_CORE,
// h+2*NUM_THREAD_PER_CORE. idx/idx2/idx3 are independent packed-pixel cursors.
// Call order per tile: start; for each RGB plane load x, start2, then 16 exe
// calls with successive weight rows; finally done. Accumulation spans all RGB.
// --------------------------------------------------------------------------

vint16 llm_vision_encoder::w[6];

_share vint16 llm_vision_encoder::x[128];

vint32 llm_vision_encoder::_A;

vint32 llm_vision_encoder::_B;

vint32 llm_vision_encoder::_C;

int llm_vision_encoder::idx; 

int llm_vision_encoder::idx2;

int llm_vision_encoder::idx3;

// --------------------------------------------------------------------------
// llm_vision_encoder::start -- begin one patch/output tile.
// For every patch lane l: _A[l]=_B[l]=_C[l]=0.
// Set idx=idx2=idx3=0. Call once before all three color planes, so the ensuing
// 48 row updates accumulate the full 3*16*16=768 input dot product.
// Overwrites accumulator/cursor state; x and w are not initialized here.
// --------------------------------------------------------------------------

_kernel_ void llm_vision_encoder::start() { 
   _A = 0;
   _B = 0;
   _C = 0;
   idx=0;
   idx2=0;
   idx3=0;
}

// --------------------------------------------------------------------------
// llm_vision_encoder::start2 -- rewind for the newly loaded color plane.
// State transition: idx=idx2=idx3=0; _A, _B and _C are unchanged.
// This retains the accumulated contribution of preceding colors while reusing
// x[0..127] for the next plane. It performs no dot product or floating math.
// --------------------------------------------------------------------------

_kernel_ void llm_vision_encoder::start2() { 
   idx=0;
   idx2=0;
   idx3=0;
}

// --------------------------------------------------------------------------
// llm_vision_encoder::exe -- add one 16-pixel row to three output channels.
// Let r be the current row, l a patch lane, and p[k,l] the signed pixel at
// column k=0..15, decoded as B0/B1 of x[8*r+k/2][l]. Let
// W_h[k]=w[2*h+k/8][k%8], h=0,1,2, be the three scalar weight rows.
//   _A[l] += SUM(k=0..15) p[k,l]*W_0[k]
//   _B[l] += SUM(k=0..15) p[k,l]*W_1[k]
//   _C[l] += SUM(k=0..15) p[k,l]*W_2[k].
// All three cursors advance by 8 packed words. The caller loads the next weight
// row before the next call. Accumulators are retained between rows and colors.
// --------------------------------------------------------------------------

_kernel_ void llm_vision_encoder::exe() {
   _A += B0(x[idx]) * w[0][0];
   _A += B1(x[idx]) * w[0][1];
   idx++;
   _A += B0(x[idx]) * w[0][2];
   _A += B1(x[idx]) * w[0][3];
   idx++;
   _A += B0(x[idx]) * w[0][4];
   _A += B1(x[idx]) * w[0][5];
   idx++;
   _A += B0(x[idx]) * w[0][6];
   _A += B1(x[idx]) * w[0][7];
   idx++;
   _A += B0(x[idx]) * w[1][0];
   _A += B1(x[idx]) * w[1][1];
   idx++;
   _A += B0(x[idx]) * w[1][2];
   _A += B1(x[idx]) * w[1][3];
   idx++;
   _A += B0(x[idx]) * w[1][4];
   _A += B1(x[idx]) * w[1][5];
   idx++;
   _A += B0(x[idx]) * w[1][6];
   _A += B1(x[idx]) * w[1][7];
   idx++;

   _B += B0(x[idx2]) * w[2][0];
   _B += B1(x[idx2]) * w[2][1];
   idx2++;
   _B += B0(x[idx2]) * w[2][2];
   _B += B1(x[idx2]) * w[2][3];
   idx2++;
   _B += B0(x[idx2]) * w[2][4];
   _B += B1(x[idx2]) * w[2][5];
   idx2++;
   _B += B0(x[idx2]) * w[2][6];
   _B += B1(x[idx2]) * w[2][7];
   idx2++;
   _B += B0(x[idx2]) * w[3][0];
   _B += B1(x[idx2]) * w[3][1];
   idx2++;
   _B += B0(x[idx2]) * w[3][2];
   _B += B1(x[idx2]) * w[3][3];
   idx2++;
   _B += B0(x[idx2]) * w[3][4];
   _B += B1(x[idx2]) * w[3][5];
   idx2++;
   _B += B0(x[idx2]) * w[3][6];
   _B += B1(x[idx2]) * w[3][7];
   idx2++;

   _C += B0(x[idx3]) * w[4][0];
   _C += B1(x[idx3]) * w[4][1];
   idx3++;
   _C += B0(x[idx3]) * w[4][2];
   _C += B1(x[idx3]) * w[4][3];
   idx3++;
   _C += B0(x[idx3]) * w[4][4];
   _C += B1(x[idx3]) * w[4][5];
   idx3++;
   _C += B0(x[idx3]) * w[4][6];
   _C += B1(x[idx3]) * w[4][7];
   idx3++;
   _C += B0(x[idx3]) * w[5][0];
   _C += B1(x[idx3]) * w[5][1];
   idx3++;
   _C += B0(x[idx3]) * w[5][2];
   _C += B1(x[idx3]) * w[5][3];
   idx3++;
   _C += B0(x[idx3]) * w[5][4];
   _C += B1(x[idx3]) * w[5][5];
   idx3++;
   _C += B0(x[idx3]) * w[5][6];
   _C += B1(x[idx3]) * w[5][7];
   idx3++;
}

// --------------------------------------------------------------------------
// llm_vision_encoder::done -- export the three complete INT32 dot products.
// For every lane l, overwrite w with the bit halves:
//   (w[0,l],w[3,l]) = (LO(_A[l]),HI(_A[l]))
//   (w[1,l],w[4,l]) = (LO(_B[l]),HI(_B[l]))
//   (w[2,l],w[5,l]) = (LO(_C[l]),HI(_C[l])).
// The projector gathers separate low/high planes into adjacent SRAM halves.
// Weights are destroyed only after all 768 products have accumulated; the FPU
// then converts INT32, applies weight_scale and adds position. No scale here.
// --------------------------------------------------------------------------

_kernel_ void llm_vision_encoder::done() { 
   w[0] = ACC_LO(_A);
   w[1] = ACC_LO(_B);
   w[2] = ACC_LO(_C);
   w[3] = ACC_HI(_A);
   w[4] = ACC_HI(_B);
   w[5] = ACC_HI(_C);
}

// Each core receives the same packed INT8 weights and its own INT16 tokens.
// Total DDR weight reuse is LINEAR_Q8_BATCH across four cores; local reuse
// is LINEAR_Q8_PCORE_BATCH. Each matmul call consumes 16 input elements.
// --------------------------------------------------------------------------
// linear_q8 state and notation.
// For local token i, x[2*i] and x[2*i+1] hold 16 signed INT16 activation values
// X_i[k]=x[2*i+k/8][k%8], k=0..15. Each w[h] vector holds two signed INT8 weights
// per output lane l: W[2*h,l]=B0(w[h,l]), W[2*h+1,l]=B1(w[h,l]), h=0..7.
// acc[i,l] is the INT32 dot for token i and output lane l in the current group.
// Core c owns global token batch_base+4*i+c. Each thread owns eight output
// channels. Call begin once, matmul GS/16 times, end once per group/output tile.
// --------------------------------------------------------------------------

_share vint16 linear_q8::x[2*LINEAR_Q8_PCORE_BATCH];
vint16 linear_q8::w[LLM_GS];
vint32 linear_q8::acc[LINEAR_Q8_PCORE_BATCH];

// --------------------------------------------------------------------------
// linear_q8::matmul_begin -- clear one quantization group's accumulators.
//   acc[i,l]=0 for i=0..LINEAR_Q8_PCORE_BATCH-1 and every output lane l.
// Weight/activation buffers are untouched. Slots for a short batch are also
// cleared, but only valid tokens are loaded/exported by the MCORE worker.
// --------------------------------------------------------------------------

_kernel_ void linear_q8::matmul_begin() { 
   int i;
#pragma unroll
   for(i=0;i < LINEAR_Q8_PCORE_BATCH;i++)
      acc[i] = 0;
}

// --------------------------------------------------------------------------
// linear_q8::matmul -- add a 16-input block to all local token/output dots.
// Using X_i and W defined above, for every local token i and output lane l:
//   acc[i,l] += SUM(k=0..15) X_i[k]*W[k,l].
// B0/B1 sign-extend both packed weight bytes before multiplication by INT16
// activations. Each weight vector is reused across every local token slot.
// The same acc survives successive blocks; with GS=32, two calls complete one
// group dot. x/w must be reloaded with each block before the call.
// --------------------------------------------------------------------------

_kernel_ void linear_q8::matmul() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_Q8_PCORE_BATCH;i++)
   {
      acc[i] += B0(w[0])*x[2*i][0];
      acc[i] += B1(w[0])*x[2*i][1];
      acc[i] += B0(w[1])*x[2*i][2];
      acc[i] += B1(w[1])*x[2*i][3];
      acc[i] += B0(w[2])*x[2*i][4];
      acc[i] += B1(w[2])*x[2*i][5];
      acc[i] += B0(w[3])*x[2*i][6];
      acc[i] += B1(w[3])*x[2*i][7];

      acc[i] += B0(w[4])*x[2*i+1][0];
      acc[i] += B1(w[4])*x[2*i+1][1];
      acc[i] += B0(w[5])*x[2*i+1][2];
      acc[i] += B1(w[5])*x[2*i+1][3];
      acc[i] += B0(w[6])*x[2*i+1][4];
      acc[i] += B1(w[6])*x[2*i+1][5];
      acc[i] += B0(w[7])*x[2*i+1][6];
      acc[i] += B1(w[7])*x[2*i+1][7];
   }
}

// Export INT32 results through the weight registers after the complete group.
// Each local token needs two registers; the Q8 worker checks this capacity.
// --------------------------------------------------------------------------
// linear_q8::matmul_end -- export completed group dots and overwrite weights.
// For i=0..LINEAR_Q8_PCORE_BATCH-1 and each output lane l:
//   w[2*i,l]=LO(acc[i,l]); w[2*i+1,l]=HI(acc[i,l]).
// The caller's PACK32 transfer interleaves these halves into signed INT32 words.
// This requires 2*LINEAR_Q8_PCORE_BATCH<=LLM_GS. The next group reloads weights;
// FPU dequantization by BF16 activation and FP16 weight scales happens in vlm.m.
// --------------------------------------------------------------------------

_kernel_ void linear_q8::matmul_end() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_Q8_PCORE_BATCH;i++)
   {
      w[2*i] = ACC_LO(acc[i]);
      w[2*i+1] = ACC_HI(acc[i]);
   }
}


// INT16 token-parallel workers share storage. Q*K^T needs four local
// accumulators per core; generic/P*V use only the first two. Each exported
// INT32 value takes two weight registers after the group has completed.
// --------------------------------------------------------------------------
// linear_i16 shared state for the generic/P*V and Q*K^T mappings.
// x[i][k] is one local token's INT16 activation, k=0..7. w[k,l] is the INT16
// weight for input k and output lane l. acc[i,l] is the signed INT32 group dot.
// All workers use the same arrays; the QK capacity is larger. Generic workers
// process i<LINEAR_I16_PCORE_BATCH; QK workers process i<LINEAR_I16_QK_PCORE_BATCH.
// Generic token ownership on core c: batch_base+4*i+c (two slots for batch 8).
// QK ownership on core c=2*k+h: token=batch_base+2*i+k, group=h (four slots for
// batch 8). The caller enables this two-group mapping only for N=64, GS=32.
// Per group: begin, GS/8 matmul calls, end. Scaling/reduction over groups is FPU.
// --------------------------------------------------------------------------

_share vint16 linear_i16::x[LINEAR_I16_QK_PCORE_BATCH];
vint16 linear_i16::w[LLM_GS];
vint32 linear_i16::acc[LINEAR_I16_QK_PCORE_BATCH];

// --------------------------------------------------------------------------
// linear_i16::matmul_begin -- begin a generic/P*V group dot.
//   acc[i,l]=0, i=0..LINEAR_I16_PCORE_BATCH-1, every output lane l.
// Only the generic token slots are reset. x and w are untouched; larger QK-only
// slots are unused in this path.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul_begin() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_PCORE_BATCH;i++)
      acc[i] = 0;
}

// --------------------------------------------------------------------------
// linear_i16::matmul -- add eight inputs for generic linear or P*V.
// For i=0..LINEAR_I16_PCORE_BATCH-1 and each output lane l:
//   acc[i,l] += SUM(k=0..7) x[i,k]*w[k,l].
// Both operands are signed INT16. x/w hold the current block of eight inputs;
// repeated calls build the current GS-element INT32 group dot. No scaling or
// bias is applied. Four calls cover GS=32.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_PCORE_BATCH;i++)
   {
      acc[i] += w[0]*x[i][0];
      acc[i] += w[1]*x[i][1];
      acc[i] += w[2]*x[i][2];
      acc[i] += w[3]*x[i][3];
      acc[i] += w[4]*x[i][4];
      acc[i] += w[5]*x[i][5];
      acc[i] += w[6]*x[i][6];
      acc[i] += w[7]*x[i][7];
   }
}

// --------------------------------------------------------------------------
// linear_i16::matmul_end -- export generic/P*V group dots.
// For i=0..LINEAR_I16_PCORE_BATCH-1, every output lane l:
//   w[2*i,l]=LO(acc[i,l]); w[2*i+1,l]=HI(acc[i,l]).
// Overwrites weights after the complete group. PACK32 joins the halves; the
// MCORE/FPU path applies BF16 activation/weight scales and accumulates groups.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul_end() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_PCORE_BATCH;i++)
   {
      w[2*i] = ACC_LO(acc[i]);
      w[2*i+1] = ACC_HI(acc[i]);
   }
}

// --------------------------------------------------------------------------
// linear_i16::matmul_qk_begin -- begin a Q*K^T group dot.
//   acc[i,l]=0, i=0..LINEAR_I16_QK_PCORE_BATCH-1, every output lane l.
// This clears the larger set of token slots required when two cores cooperate
// on the two groups of one token. It does not clear only the generic slots.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul_qk_begin() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_QK_PCORE_BATCH;i++)
      acc[i] = 0;
}

// --------------------------------------------------------------------------
// linear_i16::matmul_qk -- add eight inputs for the Q*K^T mapping.
// For i=0..LINEAR_I16_QK_PCORE_BATCH-1 and every output lane l:
//   acc[i,l] += SUM(k=0..7) x[i,k]*w[k,l].
// The arithmetic is identical to matmul; the local token count is larger.
// Each core accumulates only its assigned group of 32 head channels, requiring
// four calls. In attention, x is quantized Q and w is quantized K. Combining
// the two scaled groups and applying 1/sqrt(head_width) occurs in vlm.m via
// its scale parameter. This worker does not compute softmax.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul_qk() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_QK_PCORE_BATCH;i++)
   {
      acc[i] += w[0]*x[i][0];
      acc[i] += w[1]*x[i][1];
      acc[i] += w[2]*x[i][2];
      acc[i] += w[3]*x[i][3];
      acc[i] += w[4]*x[i][4];
      acc[i] += w[5]*x[i][5];
      acc[i] += w[6]*x[i][6];
      acc[i] += w[7]*x[i][7];
   }
}

// --------------------------------------------------------------------------
// linear_i16::matmul_qk_end -- export Q*K^T group dots.
// For i=0..LINEAR_I16_QK_PCORE_BATCH-1, every output lane l:
//   w[2*i,l]=LO(acc[i,l]); w[2*i+1,l]=HI(acc[i,l]).
// With four local token slots this uses all eight weight vectors. The MCORE
// PACK32 gather orders results as [token][group][output]; the FPU converts and
// scales each group's INT32 dots. No group reduction takes place here.
// --------------------------------------------------------------------------

_kernel_ void linear_i16::matmul_qk_end() {
   int i;
#pragma unroll
   for(i=0;i < LINEAR_I16_QK_PCORE_BATCH;i++)
   {
      w[2*i] = ACC_LO(acc[i]);
      w[2*i+1] = ACC_HI(acc[i]);
   }
}

