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

_share vint16 llm::x[2];
vint16 llm::y[2];
vint16 llm::w[LLM_GS];
vint32 llm::acc;


// --------------------------------------------------------------------------
// llm::matmul_begin
//
// Reset acc[l]=0 for each output lane l before one quantization group.
// Activations are INT16, weights are signed INT4. Shared x contains 16
// activation values; thread-private weight vectors correspond to output lanes.
// No input load, scale application or floating conversion occurs here.
// --------------------------------------------------------------------------

_kernel_ void llm::matmul_begin() {
   acc = 0;
}

// --------------------------------------------------------------------------
// llm::matmul
//
// Accumulate a 16-element input block, NOT a whole 32-element group.
// For output lane l: acc[l] += SUM(k=0..15) X[k]*W[k,l], where
//   X[k]=x[k/8][k%8] (signed INT16),
//   W[k,l]=N(k%4)(w[k/4,l]) (signed INT4).
// N0..N3 sign-extend consecutive low-to-high nibbles; B0/B1 sign-extend bytes.
// Caller reloads each block; for GS=32 two calls complete one group.
// Weights are reused across activation products; output lanes are independent.
// --------------------------------------------------------------------------

_kernel_ void llm::matmul() {
   int i;

   acc += N0(w[0])*x[0][0];
   acc += N1(w[0])*x[0][1];
   acc += N2(w[0])*x[0][2];
   acc += N3(w[0])*x[0][3];
   acc += N0(w[1])*x[0][4];
   acc += N1(w[1])*x[0][5];
   acc += N2(w[1])*x[0][6];
   acc += N3(w[1])*x[0][7]; 
   acc += N0(w[2])*x[1][0];
   acc += N1(w[2])*x[1][1];
   acc += N2(w[2])*x[1][2];
   acc += N3(w[2])*x[1][3];
   acc += N0(w[3])*x[1][4];
   acc += N1(w[3])*x[1][5];
   acc += N2(w[3])*x[1][6];
   acc += N3(w[3])*x[1][7]; 
}

// --------------------------------------------------------------------------
// llm::matmul_end
//
// Export accumulator bits: y[0,l]=ACC_LO(acc[l]), y[1,l]=ACC_HI(acc[l]).
// PACK32 in llm.m joins the halves into signed INT32 words. This does NOT
// convert the sum to BF16. The FPU subsequently converts INT32 and applies
// group scales. Call after all blocks of the group; accumulator is not reset.
// --------------------------------------------------------------------------

_kernel_ void llm::matmul_end() { 
   y[0] = ACC_LO(acc); 
   y[1] = ACC_HI(acc); 
}

_share vint16 llm_q8::x[2];
vint16 llm_q8::y[2];
vint16 llm_q8::w[LLM_GS];
vint32 llm_q8::acc;


// --------------------------------------------------------------------------
// llm_q8::matmul_begin
//
// Reset acc[l]=0 for each output lane l before one quantization group.
// Activations are INT16, weights are signed INT8. Shared x contains 16
// activation values; thread-private weight vectors correspond to output lanes.
// No input load, scale application or floating conversion occurs here.
// --------------------------------------------------------------------------

_kernel_ void llm_q8::matmul_begin() { 
   acc = 0;
}

// --------------------------------------------------------------------------
// llm_q8::matmul
//
// Accumulate a 16-element input block, NOT a whole 32-element group.
// For output lane l: acc[l] += SUM(k=0..15) X[k]*W[k,l], where
//   X[k]=x[k/8][k%8] (signed INT16),
//   W[k,l]=B(k%2)(w[k/2,l]) (signed INT8).
// N0..N3 sign-extend consecutive low-to-high nibbles; B0/B1 sign-extend bytes.
// Caller reloads each block; for GS=32 two calls complete one group.
// Weights are reused across activation products; output lanes are independent.
// --------------------------------------------------------------------------

_kernel_ void llm_q8::matmul() { 
   acc += B0(w[0])*x[0][0];
   acc += B1(w[0])*x[0][1];
   acc += B0(w[1])*x[0][2];
   acc += B1(w[1])*x[0][3];
   acc += B0(w[2])*x[0][4];
   acc += B1(w[2])*x[0][5];
   acc += B0(w[3])*x[0][6];
   acc += B1(w[3])*x[0][7]; 
   acc += B0(w[4])*x[1][0];
   acc += B1(w[4])*x[1][1];
   acc += B0(w[5])*x[1][2];
   acc += B1(w[5])*x[1][3];
   acc += B0(w[6])*x[1][4];
   acc += B1(w[6])*x[1][5];
   acc += B0(w[7])*x[1][6];
   acc += B1(w[7])*x[1][7]; 
}

// --------------------------------------------------------------------------
// llm_q8::matmul_end
//
// Export accumulator bits: y[0,l]=ACC_LO(acc[l]), y[1,l]=ACC_HI(acc[l]).
// PACK32 in llm.m joins the halves into signed INT32 words. This does NOT
// convert the sum to BF16. The FPU subsequently converts INT32 and applies
// group scales. Call after all blocks of the group; accumulator is not reset.
// --------------------------------------------------------------------------

_kernel_ void llm_q8::matmul_end() { 
   y[0] = ACC_LO(acc);
   y[1] = ACC_HI(acc);
}

vint16 llm_dotproduct::x[12];

// --------------------------------------------------------------------------
// llm_dotproduct::dummy
//
// No-op anchor for the llm_dotproduct register namespace: x[0]=x[0].
// x[12] is thread-private vector storage used by dot_product2's transfer-based
// transpose. This function performs no dot product and is not launched by
// that worker; it gives the storage namespace a kernel definition.
// --------------------------------------------------------------------------

_kernel_ void llm_dotproduct::dummy() {
    x[0]=x[0];
}


