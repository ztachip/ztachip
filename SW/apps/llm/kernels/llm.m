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

#include <stdbool.h> 
#include <assert.h>
#include <stdint.h>
#include <stdlib.h> 
#include <math.h>
#include "../../../../SW/base/types.h"
#include "../../../../SW/base/ztalib.h"
#include "../../../../SW/base/ztalog.h"
#include "../../../../SW/src/soc.h"
#include "../../../../SW/base/util.h"
#include "llm_m.h" 
#include "llm_p.h"
#include "llm.p.img"


// --------------------------------------------------------------------------
// LLM formats, execution and notation
//
// Documentation of the supplied implementation; executable code is unchanged.
// Indices and summation limits are defined at each function. Approximate formulas
// reflect FPU arithmetic, not guarantees of IEEE library-function equivalence.
// float16_t is a bit container: most LLM activations/results here are BF16;
// matmul weight scales and token-embedding scales/results are IEEE FP16.
// PCORE dot products use INT16 activations and packed signed INT4/INT8 weights.
// PACK32 assembles INT32 bits; x1=(int32 *) requests numerical FPU conversion.
// A float SCRATCH field can therefore temporarily contain INT32 bit patterns.
// DTYPE(INT16) transfers raw 16-bit pieces, including halves of FP32/INT32.
// Public matrix strides count elements; FPU ':step' increments are bytes.
// BARRIER orders queued accelerator work; kernel_llm_done is the host wait.
// Caller-owned buffers must survive until completion and obey cache-coherence
// requirements. Embedding and selection functions explicitly wait internally.
// Request-ID parameters are unused by these implementations. Static buffers and
// shared SCRATCH usage require the established serialized kernel scheduling.
// Dimensions/padding not checked in code are documented as caller requirements.
// This file retains existing edge-case behavior; documentation is not a bug fix.
// --------------------------------------------------------------------------

>DECLARE_MODULE; 

//----------------------------------------------------------------------------
// Perform matmul operation between activation and weights
// y[D]=x[N]*w[D][N]
// This operation is the dominant cost of LLM since this step is where most weights
// are transfered from DDR to ztachip.
// Weight traffic is a major cost; the actual bottleneck depends on workload.
// Weights in Q4 quantization
// The most critical aspects are the memory transfer of the weights. This is the dominant cost
// Weight tensors are reformat so that weights are transfered in burst mode. 
// Weight reformat is done offline when we convert from GGUF to ZUF
// PCORE computes integer dots; FPU converts, scales and accumulates results.
// C/C++ reference implementation
//  llm_sim.cpp:matmul_q4
// *** Note *** that reference implementation does not have weights memory layout of ztachip so the 
// implementation is very different but it shows the expected functions.
//----------------------------------------------------------------------------

#define MATMUL_BATCH (VECTOR_WIDTH*NUM_THREAD_PER_CORE) 

typedef struct { 
   int N;
   int D;
   int GS;
   int tokens;
   unsigned int x_v;
   unsigned int x_s;
   unsigned int w_v;
   unsigned int w_s;
   unsigned int result;
   unsigned int bias;
   float scale;
   // INT16 linear views: row pitches in elements (not bytes).
   int input_stride;
   int output_stride;
} REQUEST;

// --------------------------------------------------------------------------
// invsqrt
//
// Internal SCRATCH helper; x[cnt], y[cnt], temp[cnt], temp2[cnt] are FP32.
// For each positive input u=x[i], start r0=FPU_INVSQRT(u), then perform
//   r(k+1)=r(k)*(1.5-0.5*u*r(k)*r(k)), k=0..3; y[i]=r4 ~= 1/sqrt(u).
// temp2 holds u/2; temp holds the correction. Four refinements, no host math.
// The helper does not add epsilon or special-case invalid/zero inputs.
// --------------------------------------------------------------------------

static inline void invsqrt(int cnt,float *x,float *y,float *temp,float *temp2)
{
   >FPU.INVSQRT(n=cnt,y=(float *)y,x=(float *)x)...; // Initial estimate

   >FPU.MAC(n=cnt,y=(float *)temp2,x1=(float *)x,x2=0.5)...;

   for(int i=0;i < 4;i++) {  
      >FPU.MAC(n=cnt,y=(float *)temp,a=0.0,x1=(float *)y,x2=(float *)y)...;

      >FPU.MAC(n=cnt,y=(float *)temp,a=1.5,x1=(float *)temp,x2=(float *)temp2,c=-1.0)...;

      if(i==3)
      {
         >FPU.MAC(n=cnt,y=(float *)y,a=0.0,x1=(float *)temp,x2=(float *)y);
      }
      else
      {
         >FPU.MAC(n=cnt,y=(float *)y,a=0.0,x1=(float *)temp,x2=(float *)y)...;
      }
   }
}

// --------------------------------------------------------------------------
// reciprocal
//
// Internal SCRATCH helper. xfmt includes input format and address mode;
// x may contain BF16 bits even though its C pointer type is float*.
// y[cnt] and temp[cnt] contain FP32; keep input and work buffers separate.
// For each decoded u=x[i]: r0=FPU_RECIPROCAL(u),
//   r(k+1)=r(k)*(2-u*r(k)), k=0..2; y[i]=r3 ~= 1/u.
// Three Newton refinements; cnt==1 uses scalar, otherwise vector instructions.
// Zero/non-finite behavior is delegated to the FPU.
// --------------------------------------------------------------------------

static inline void reciprocal(int cnt,float *x,int xfmt,float *y,float *temp)
{
   if(cnt==1) {
   >FPU.RECIPROCAL(n=cnt,y=(float *)y,x=(xfmt)x)...;

   >FPU.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y)...;

   >FPU.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y)...;

   >FPU.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y);
   } else {
   >FPU.V.RECIPROCAL(n=cnt,y=(float *)y,x=(xfmt)x)...;

   >FPU.V.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.V.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y)...;

   >FPU.V.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.V.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y)...;

   >FPU.V.MAC(N=cnt,y=(float *)temp,a=2.0,x1=(xfmt)x,x2=(float *)y,c=-1.0)...;

   >FPU.V.MAC(N=cnt,y=(float *)y,x1=(float *)temp,x2=(float *)y);
   }
}

// --------------------------------------------------------------------------
// exponent
//
// Internal range-reduced exponential on N FP32 SCRATCH elements.
// For each original u=x[i], using the rounded constants in the instructions:
//   k=floor(u*1.442695), r=u-k*0.69314718,
//   P6(r)=1+r+r^2/2+r^3/6+r^4/24+r^5/120+r^6/720,
//   y[i] ~= bias + 2^k*P6(r).
// The polynomial is evaluated in Horner order with rounded coefficients.
// x is overwritten by r; tmp1 holds k, tmp2 temporarily holds INT16 k bits,
// and tmp3 holds 2^k. y and temporary arrays need N FP32-sized slots.
// yfmt is unused in this implementation: output instructions always use FP32.
// This is an approximation over the FPU's supported range, not an IEEE expf.
// --------------------------------------------------------------------------

static inline void exponent(int N,float *x,float *y,float *tmp1,float *tmp2,float *tmp3,float bias,int yfmt) { 
   >FPU.V.MAC.FLOOR(n=N,y=(float *)tmp1,c=1.442695,x1=(float *)x); // tmp1= floor(x/ln2)

   >FPU.V.MAC(n=N,y=(int16 *)tmp2,x1=(float *)tmp1)...; // tmp2 = INT16(k)

   >FPU.V.EXP(n=N,y=(float *)tmp3,x=(int16 *)tmp2)...; // tmp3 = 2^k 

   >FPU.V.MAC(n=N,y=(float *)x,a=(float *)x,c=-0.69314718,x1=(float *)tmp1)...; // x = x-tmp1*(ln2)

   >FPU.V.MAC(n=N,y=(float *)y,a=0.00833333,c=0.00138889,x1=(float *)x)...; // y= 0.00833333 + x*0.00138889

   >FPU.V.MAC(n=N,y=(float *)y,a=0.04166667,x1=(float *)x,x2=(float *)y)...; // y= 0.04166667 + x*y

   >FPU.V.MAC(n=N,y=(float *)y,a=0.16666667,x1=(float *)x,x2=(float *)y)...; // y=0.16666667 + x*y

   >FPU.V.MAC(n=N,y=(float *)y,a=0.5,x1=(float *)x,x2=(float *)y)...; // y=0.5 + x*y

   >FPU.V.MAC(n=N,y=(float *)y,a=1.0,x1=(float *)x,x2=(float *)y)...; // y=1 + x*y

   >FPU.V.MAC(n=N,y=(float *)y,a=1.0,x1=(float *)x,x2=(float *)y)...; // y=1 + x*y

   >FPU.V.MAC(n=N,y=(float *)y,a=(float)bias,x1=(float *)tmp3,x2=(float *)y); // y=y*tmp3
}
 

typedef struct
{
   float       bias[MATMUL_BATCH*NUM_PCORE]; 
   float       s4[MATMUL_BATCH*NUM_PCORE]; 
   float       s3[MATMUL_BATCH*NUM_PCORE];
   float16_t   s2[2*NUM_PCORE];
   float16_t   s1[MATMUL_BATCH*NUM_PCORE];
} matmul_ws;

// --------------------------------------------------------------------------
// matmul_q4
//
// Single-vector grouped matrix product, G=N/GS; i=0..N-1, o=0..D-1.
// Logical qx[i] is INT16; sx[g] is BF16. Logical qw[o,i] is signed 4-bit;
// sw[g,o] is IEEE FP16. Decode scales before evaluating:
//   dot[o,g]=SUM(j=0..GS-1) qx[g*GS+j]*qw[o,g*GS+j]
//   result[o]=BF16_encode(SUM(g=0..G-1) sx[g]*sw[g,o]*dot[o,g]).
// No bias, activation or extra output multiplier. Group dots are exported as
// INT32; FPU accumulation is FP32 until the final group writes BF16.
// Weight scales have physical shape [G][D], not [D][G].
// With VECTOR_WIDTH=LLM_GS=8, packed 16-bit weight words have shape
// [GS/16][G][D/8][4][8]. For i=g*GS+j, select word
// [j/16][g][o/8][(j%16)/4][o%8], then signed nibble j%4.
// Activations/scales are contiguous [N]/[G]. Weights must be target-reordered.
// GS must be divisible by 16; N must contain complete GS groups. Output tiles
// are rounded to a multiple
// of NUM_THREAD_PER_CORE: use compatible D/padding, not arbitrary unpadded tails.
// Internal REQUEST worker: pid=0/1 partitions output tiles and selects one
// SCRATCH half. PCOREs parallelize quantization groups of the SAME token;
// this differs from the token-parallel workers in vlm.m. Each PCORE call
// consumes 16 inputs; PACK32 interleaves exported low/high halves.
// --------------------------------------------------------------------------

static void matmul_q4(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   int x,y,ystart,ymax;
   int nth,gs,cnt,cnt2;
   int FACTOR,N,ii,sz,s,e;
   uint32_t resp;
   matmul_ws *ws; 
   uint32_t y_type,a_type,a;
   float16_t *s1,*s2;
   float *s3;

   ws = (matmul_ws *)((pid==0)?0:(SRAM_SIZE/2));
   cnt2 = NUM_PCORE;
   cnt = MATMUL_BATCH;
   FACTOR = req->GS/LLM_GS;
   N = req->N/req->GS;
   sz = req->D/2;
   sz = ((sz + cnt -1)/cnt)*cnt;
   if(sz > req->D)
      sz = req->D;
   ystart = (pid==0)?0:sz;
   ymax = (pid==0)?sz:req->D;

   for(y=ystart;y < ymax;y += MATMUL_BATCH) 
   {
      cnt = (ymax-y); 
      if(cnt > MATMUL_BATCH)
         cnt = MATMUL_BATCH;
      cnt = ((cnt+NUM_THREAD_PER_CORE-1)/NUM_THREAD_PER_CORE)*NUM_THREAD_PER_CORE;
      nth = cnt/VECTOR_WIDTH;
      s=((LLM_GS/2)*VECTOR_WIDTH)*y/VECTOR_WIDTH;
      e=((LLM_GS/2)*VECTOR_WIDTH)*(y+cnt)/VECTOR_WIDTH;

      > $W_SCALE_D := DTYPE(INT16)SCRATCH((uint32_t)ws->s1,NUM_PCORE,cnt)[$][0:cnt-1];
      
      > $W_SCALE_S := DTYPE(INT16)MEM(req->w_s,req->N/req->GS,req->D)[$][y:y+cnt-1];

      for(x=0;x < N;x+=NUM_PCORE) 
      {
         cnt2 = N-x;
         if(cnt2 > NUM_PCORE)
            cnt2 = NUM_PCORE;
      
         > $X_D := DTYPE(INT16)PCORE[0:cnt2-1].llm::x[:][:];         
         > $X_S := DTYPE(INT16)MEM(req->x_v,req->N/req->GS,FACTOR*LLM_GS)[x:x+cnt2-1][$];  
         > $W_S := DTYPE(INT16)MEM(req->w_v,FACTOR/2,(req->N/req->GS),(req->D/VECTOR_WIDTH)*(LLM_GS/2)*VECTOR_WIDTH)[$][x:x+cnt2-1][s:e-1];
         > $W_D := DTYPE(INT16)PCORE[0:cnt2-1].THREAD[0:nth-1].llm::w[0:LLM_GS/2-1][:];

         for(gs=0;gs < FACTOR;gs+=2) { 

            // Cannot fit the whole group in PCORE
            // So do dot product in multiple steps and add results together

            > $X_D <= $X_S[gs*LLM_GS:gs*LLM_GS+2*LLM_GS-1];  
            > $W_D <= $W_S[gs/2];
   
            if(gs==0) {
               > EXE_LOCKSTEP(llm::matmul_begin,cnt2);  // First interation 
            }
            > EXE_LOCKSTEP(llm::matmul,cnt2);
            if(gs==(FACTOR-2)) {
               > EXE_LOCKSTEP(llm::matmul_end,cnt2); // Last interation, prepare results to send out
            }
            ztaTaskYield();
         }

         // Send scales of weights to SRAM,  
         > $W_SCALE_D[0:cnt2-1] <= $W_SCALE_S[x:x+cnt2-1];

         // Send scales of x to SRAM,
         > DTYPE(INT16)SCRATCH((uint32_t)ws->s2,NUM_PCORE)[0:cnt2-1] <= DTYPE(INT16)MEM(req->x_s,req->N/req->GS)[x:x+cnt2-1];  

         // Send results from HART0 to SRAM    
         > DTYPE(INT16)SCRATCH((uint32_t)ws->s3,cnt2,cnt,2)[:][:][:] <= PACK32 DTYPE(INT16)PCORE[:].THREAD[0:nth-1].llm::y(2,VECTOR_WIDTH)[:][:];  

         ztaTaskYield();

         // Perform the scaling for final results

         for(ii=0,s1=ws->s1,s2=ws->s2,s3=ws->s3;
            ii < cnt2;
            ii++,s2++,s1 += cnt,s3 += cnt) {
               
               y_type = ((ii==(cnt2-1) && (x+NUM_PCORE)>=N)?FPU_SET_W_BFLOAT:FPU_SET_W_FP32)|FPU_SET_M_ADDR;
               a_type = (((x==0) && (ii==0))?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;
               a = (uint32_t)(((x==0) && (ii==0))?0:ws->s4);

               if(ii==(cnt2-1))
               {
                  >FPU.V.MAC(N=cnt,y=(y_type)ws->s4,A=(a_type)a,c=(bfloat *)s2,x2=(float16 *)s1,x1=(int32 *)s3);
               }
               else
               {
                  >FPU.V.MAC(N=cnt,y=(y_type)ws->s4,A=(a_type)a,c=(bfloat *)s2,x2=(float16 *)s1,x1=(int32 *)s3)...;
               }
         }
         ztaTaskYield();
      }
      // Snd results to DDR when FPU computation completed
      > DTYPE(INT16)MEM(req->result,(pid==0)?sz:req->D)[y:(y+cnt)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->s4)[0:cnt-1]; 
   }
}

// --------------------------------------------------------------------------
// matmul_q8
//
// Single-vector grouped matrix product, G=N/GS; i=0..N-1, o=0..D-1.
// Logical qx[i] is INT16; sx[g] is BF16. Logical qw[o,i] is signed 8-bit;
// sw[g,o] is IEEE FP16. Decode scales before evaluating:
//   dot[o,g]=SUM(j=0..GS-1) qx[g*GS+j]*qw[o,g*GS+j]
//   result[o]=BF16_encode(SUM(g=0..G-1) sx[g]*sw[g,o]*dot[o,g]).
// No bias, activation or extra output multiplier. Group dots are exported as
// INT32; FPU accumulation is FP32 until the final group writes BF16.
// Weight scales have physical shape [G][D], not [D][G].
// With VECTOR_WIDTH=LLM_GS=8, packed 16-bit weight words have shape
// [GS/16][G][D/8][8][8]. For i=g*GS+j, select word
// [j/16][g][o/8][(j%16)/2][o%8], then signed byte j%2.
// Activations/scales are contiguous [N]/[G]. Weights must be target-reordered.
// GS must be divisible by 16; N must contain complete GS groups. Output tiles
// are rounded to a multiple
// of NUM_THREAD_PER_CORE: use compatible D/padding, not arbitrary unpadded tails.
// Internal REQUEST worker: pid=0/1 partitions output tiles and selects one
// SCRATCH half. PCOREs parallelize quantization groups of the SAME token;
// this differs from the token-parallel workers in vlm.m. Each PCORE call
// consumes 16 inputs; PACK32 interleaves exported low/high halves.
// Current export occurs at gs==2, so this Q8 worker assumes GS=32 for LLM_GS=8;
// the GS argument does not make its export schedule arbitrary-group safe.
// --------------------------------------------------------------------------

static void matmul_q8(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   int x,y,ystart,ymax;
   int nth,gs,cnt,cnt2;
   int FACTOR,N,ii,sz,s,e;
   uint32_t resp;
   matmul_ws *ws;
   uint32_t y_type,a_type,a;
   float16_t *s2,*s1;
   float *s3;

   ws = (matmul_ws *)((pid==0)?0:(SRAM_SIZE/2));
   cnt2 = NUM_PCORE;
   cnt = MATMUL_BATCH;
   FACTOR = req->GS/LLM_GS;
   N = req->N/req->GS;
   sz = req->D/2;
   sz = ((sz + cnt -1)/cnt)*cnt;
   if(sz > req->D)
      sz = req->D;
   ystart = (pid==0)?0:sz;
   ymax = (pid==0)?sz:req->D;

   for(y=ystart;y < ymax;y += MATMUL_BATCH) 
   {
      cnt = (ymax-y); 
      if(cnt > MATMUL_BATCH)
         cnt = MATMUL_BATCH;
      cnt = ((cnt+NUM_THREAD_PER_CORE-1)/NUM_THREAD_PER_CORE)*NUM_THREAD_PER_CORE;
      nth = cnt/VECTOR_WIDTH;
      s=(LLM_GS)*VECTOR_WIDTH*y/VECTOR_WIDTH;
      e=(LLM_GS)*VECTOR_WIDTH*(y+cnt)/VECTOR_WIDTH;

      for(x=0;x < N;x+=NUM_PCORE) 
      {
         cnt2 = N-x;
         if(cnt2 > NUM_PCORE)
            cnt2 = NUM_PCORE;
               
         > $X_D := DTYPE(INT16)PCORE[0:cnt2-1].llm_q8::x[:][:];

         > $X_S := DTYPE(INT16)MEM(req->x_v,req->N/req->GS,FACTOR*LLM_GS)[x:x+cnt2-1][$];  

         > $W_S := DTYPE(INT16)MEM(req->w_v,FACTOR/2,(req->N/req->GS),(req->D/VECTOR_WIDTH)*(LLM_GS)*VECTOR_WIDTH)[$][x:x+cnt2-1][s:e-1];

         > $W_D := DTYPE(INT16)PCORE[0:cnt2-1].THREAD[0:nth-1].llm_q8::w[0:LLM_GS-1][:];

         for(gs=0;gs < FACTOR;gs+=2) {

            // Cannot fit the whole group in PCORE
            // So do dot product in multiple steps and add results together

            > $X_D <= $X_S[gs*LLM_GS:gs*LLM_GS+2*LLM_GS-1];

            > $W_D <= $W_S[gs/2];  
   
            if(gs==0) {
               > EXE_LOCKSTEP(llm_q8::matmul_begin,cnt2);  // First interation 
            }
            > EXE_LOCKSTEP(llm_q8::matmul,cnt2);
            if(gs==2) {
               > EXE_LOCKSTEP(llm_q8::matmul_end,cnt2); // Last interation, prepare results to send out
            }
            ztaTaskYield();
         }

         // Send scales of weights to SRAM, 
         > DTYPE(INT16)SCRATCH((uint32_t)ws->s1,cnt2,cnt)[0:cnt2-1][0:cnt-1] <= DTYPE(INT16)MEM(req->w_s,req->N/req->GS,req->D)[x:x+cnt2-1][y:y+cnt-1];

         // Send scales of x to SRAM,
         > DTYPE(INT16)SCRATCH((uint32_t)ws->s2,cnt2)[:] <= DTYPE(INT16)MEM(req->x_s,req->N/req->GS)[x:x+cnt2-1];  

         // Send results from HART0 to SRAM
         > DTYPE(INT16)SCRATCH((uint32_t)ws->s3,cnt2,cnt,2)[:][:][:] <= PACK32 DTYPE(INT16)PCORE[:].THREAD[0:nth-1].llm_q8::y(2,VECTOR_WIDTH)[:][:];

         ztaTaskYield(); 

         // Perform the scaling for final result
         for(ii=0,s1=ws->s1,s2=ws->s2,s3=ws->s3;
            ii < cnt2;
            ii++,s2++,s1 += cnt,s3 += cnt) {

               y_type = ((ii==(cnt2-1) && (x+NUM_PCORE)>=N)?FPU_SET_W_BFLOAT:FPU_SET_W_FP32)|FPU_SET_M_ADDR;

               a_type = (((x==0) && (ii==0))?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;

               a = (uint32_t)(((x==0) && (ii==0))?0:ws->s4);

               if(ii==(cnt2-1))
               {
                  >FPU.V.MAC(N=cnt,y=(y_type)ws->s4,A=(a_type)a,c=(bfloat *)s2,x2=(float16 *)s1,x1=(int32 *)s3);
               }
               else
               {
                  >FPU.V.MAC(N=cnt,y=(y_type)ws->s4,A=(a_type)a,c=(bfloat *)s2,x2=(float16 *)s1,x1=(int32 *)s3)...;
               }
         }
         ztaTaskYield();
      }
      // Snd results to DDR when FPU computation completed
      > DTYPE(INT16)MEM(req->result,(pid==0)?sz:req->D)[y:(y+cnt)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->s4)[0:cnt-1]; 
   }
}

// --------------------------------------------------------------------------
// kernel_llm_matmul_q4_exe
//
// Single-vector grouped matrix product, G=N/GS; i=0..N-1, o=0..D-1.
// Logical qx[i] is INT16; sx[g] is BF16. Logical qw[o,i] is signed 4-bit;
// sw[g,o] is IEEE FP16. Decode scales before evaluating:
//   dot[o,g]=SUM(j=0..GS-1) qx[g*GS+j]*qw[o,g*GS+j]
//   result[o]=BF16_encode(SUM(g=0..G-1) sx[g]*sw[g,o]*dot[o,g]).
// No bias, activation or extra output multiplier. Group dots are exported as
// INT32; FPU accumulation is FP32 until the final group writes BF16.
// Weight scales have physical shape [G][D], not [D][G].
// With VECTOR_WIDTH=LLM_GS=8, packed 16-bit weight words have shape
// [GS/16][G][D/8][4][8]. For i=g*GS+j, select word
// [j/16][g][o/8][(j%16)/4][o%8], then signed nibble j%4.
// Activations/scales are contiguous [N]/[G]. Weights must be target-reordered.
// GS must be divisible by 16; N must contain complete GS groups. Output tiles
// are rounded to a multiple
// of NUM_THREAD_PER_CORE: use compatible D/padding, not arbitrary unpadded tails.
// Public wrapper: initializes the PCORE program, fills REQUEST and dispatches
// matmul_q4 on both harts, then queues BARRIER. _req_id is unused.
// w_v is a uint8_t storage pointer, not an unsigned numerical weight type.
// --------------------------------------------------------------------------

void kernel_llm_matmul_q4_exe(
   int _req_id,
   int N, // Dimension of _x and _w
   int D, // Result dimension _y
   int GS, // Quantized group
   int16_t *x_v, // INT16 activation [N]
   float16_t *x_s, // BF16 activation scales [N/GS]
   uint8_t *w_v, // Packed target-reordered signed weights, logical [D][N]
   float16_t *w_s, // IEEE FP16 scales [N/GS][D]
   float16_t *result
) {
   uint32_t resp;
   REQUEST req; 

   ztaInitPcore(zta_pcore_img);

   req.N = N;
   req.D = D;
   req.GS = GS;
   req.x_v = (unsigned int)x_v;
   req.x_s = (unsigned int)x_s;
   req.w_v = (unsigned int)w_v;
   req.w_s = (unsigned int)w_s;
   req.result = (unsigned int)result;

   //FLUSH_DATA_CACHE(); 

   ztaDualHartExecute(matmul_q4,&req);

   >BARRIER; 
}

// --------------------------------------------------------------------------
// kernel_llm_matmul_q8_exe
//
// Single-vector grouped matrix product, G=N/GS; i=0..N-1, o=0..D-1.
// Logical qx[i] is INT16; sx[g] is BF16. Logical qw[o,i] is signed 8-bit;
// sw[g,o] is IEEE FP16. Decode scales before evaluating:
//   dot[o,g]=SUM(j=0..GS-1) qx[g*GS+j]*qw[o,g*GS+j]
//   result[o]=BF16_encode(SUM(g=0..G-1) sx[g]*sw[g,o]*dot[o,g]).
// No bias, activation or extra output multiplier. Group dots are exported as
// INT32; FPU accumulation is FP32 until the final group writes BF16.
// Weight scales have physical shape [G][D], not [D][G].
// With VECTOR_WIDTH=LLM_GS=8, packed 16-bit weight words have shape
// [GS/16][G][D/8][8][8]. For i=g*GS+j, select word
// [j/16][g][o/8][(j%16)/2][o%8], then signed byte j%2.
// Activations/scales are contiguous [N]/[G]. Weights must be target-reordered.
// GS must be divisible by 16; N must contain complete GS groups. Output tiles
// are rounded to a multiple
// of NUM_THREAD_PER_CORE: use compatible D/padding, not arbitrary unpadded tails.
// Public wrapper: initializes the PCORE program, fills REQUEST and dispatches
// matmul_q8 on both harts, then queues BARRIER. _req_id is unused.
// w_v is a uint8_t storage pointer, not an unsigned numerical weight type. Current Q8 path expects GS=32.
// --------------------------------------------------------------------------

void kernel_llm_matmul_q8_exe(
   int _req_id,
   int N, // Dimension of _x and _w
   int D, // Result dimension _y
   int GS, // Quantized group
   int16_t *x_v, // INT16 activation [N]
   float16_t *x_s, // BF16 activation scales [N/GS]
   uint8_t *w_v, // Packed target-reordered signed weights, logical [D][N]
   float16_t *w_s, // IEEE FP16 scales [N/GS][D]
   float16_t *result
) {
   uint32_t resp;
   REQUEST req; 

   ztaInitPcore(zta_pcore_img);

   req.N = N;
   req.D = D;
   req.GS = GS;
   req.x_v = (unsigned int)x_v;
   req.x_s = (unsigned int)x_s;
   req.w_v = (unsigned int)w_v;
   req.w_s = (unsigned int)w_s;
   req.result = (unsigned int)result;

   ztaDualHartExecute(matmul_q8,&req);

   >BARRIER; 
}

//--------------------------------------------------------------------------
// Activation quantization, without the weight-layout reorder.
// Input x[N] is FP32 or BF16; output q[N] is INT16, s[N/32] is BF16.
// For group g: a=max(j=0..31) abs(x[32*g+j]), s[g]=BF16(a/8191),
// q[32*g+j]=INT16_FPU(x[32*g+j] * reciprocal(s[g])).
// Use the rounded BF16 scale for quantization as well as dequantization.
// BATCH_QUANT values are loaded once; maxima and reciprocal leave ws->x
// intact, so the scaling pass reuses it without a second DDR input read.
// The existing vector path processes at least 64 elements per final tile;
// callers must supply N divisible by 64. All encoder calls satisfy this.
//--------------------------------------------------------------------------

// Work space definition for this kernel

#define BATCH_QUANT 1024 

#define BATCH_DIVIDE 1024 

typedef struct {
   float    y16[BATCH_QUANT];
   float    x[BATCH_QUANT];
   float    y[BATCH_QUANT];
   float    temp[BATCH_QUANT];
   float    y2[BATCH_QUANT];
} quantize_ws;

// --------------------------------------------------------------------------
// kernel_llm_quantize_exe
//
// Quantize one DDR activation vector; xfmt selects FP32 or BF16 input x[N].
// Outputs: INT16 q[N] in original order, BF16 s[N/32]; no weight reordering.
// For g=0..N/32-1 and j=0..31:
//   a[g]=MAX(j=0..31) abs(decode(x[32*g+j]))
//   S[g]=BF16_decode(BF16_encode_FPU(a[g]*1.2208521548040e-4))
//   q[32*g+j]=INT16_FPU(decode(x[32*g+j])*reciprocal(S[g])).
// The constant approximates 1/8191. s stores S's BF16 encoding; reconstruction
// is q[32*g+j]*S[g]. The reciprocal uses the stored scale, not full-precision a/8191.
// Supplied RTL truncates BF16 storage and finite integer conversion; INT16
// conversion saturates to +/-32767. No explicit zero-group branch is present.
// N%32 is asserted, but each final transfer spans at least 64 values: for
// unpadded arrays, the actual supported contract is N>0 divisible by 64.
// Input stays in SCRATCH across maximum/reciprocal/scaling; reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_quantize_exe(int reqId,int N,void *x,TensorDataType xfmt,float16_t *s,int16_t *q) { 
   int cnt,cnt2,cnt3;
   unsigned int y16;
   uint32_t resp;
   int GS=32;
   int num_groups = N / GS;
   int i,j,k,m;
   int remain,remain2;
   uint32_t y;
   int group;
   uint32_t qy,qc,qx;
   quantize_ws *ws=0;

   assert((N%32)==0); 
   assert(xfmt==TensorDataTypeBFLOAT || xfmt==TensorDataTypeFloat32);


   y16 = (uint32_t)s;
   cnt=BATCH_QUANT;
   cnt2=cnt/GS;

   for(i=0,j=0;i < N;i+=cnt,j+=cnt2) 
   {
      remain = N-i;
      if(remain < 64)
         remain = 64;
      if(remain > BATCH_QUANT)
         remain = BATCH_QUANT;
      remain2 = remain/32; 

      // Find the max in the group 

      if(xfmt==TensorDataTypeBFLOAT) {
         > DTYPE(INT16)SCRATCH((uint32_t)ws->x,remain)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+remain-1];

         // Store the group maximum / 8191 as the BF16 dequantization scale.

         > FPU.V.MAX.ABS(N=remain,y=(float *)ws->y,x=(bfloat *)ws->x,g=31)...;

         >FPU.V.MAC(N=remain2,y=(bfloat *)ws->y16,x1=(float *)ws->y,x2=(float)1.2208521548040e-4);

         >DTYPE(INT16)MEM(y16,N/32)[j:j+remain2-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y16,remain2)[:];

         reciprocal(remain2,ws->y16,FPU_SET_W_BFLOAT|FPU_SET_M_ADDR,ws->y,ws->temp);

         y = (unsigned int)(&q[0]);

         // Reuse the input already in SCRATCH; maxima and reciprocal leave it intact.

         // Scale the group to INT16 

         cnt3 = num_groups-j; 
         cnt3 = MIN(cnt3,cnt2);

         > FPU.V.MAC(R=cnt3-1,N=GS,y=(int16 *)(ws->y2):GS*2,c=(float *)(ws->y):4,x1=(bfloat *)(ws->x):GS*2);

         >DTYPE(INT16)MEM(y,N)[i:(i+remain)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y2,remain)[:];   
      } else {
         > DTYPE(INT16)SCRATCH((uint32_t)ws->x,2*remain)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[2*i:2*(i+remain)-1];

         // Store the group maximum / 8191 as the BF16 dequantization scale.

         > FPU.V.MAX.ABS(N=remain,y=(float *)ws->y,x=(float *)ws->x,g=31)...;

         >FPU.V.MAC(N=remain2,y=(bfloat *)ws->y16,x1=(float *)ws->y,x2=(float)1.2208521548040e-4);

         >DTYPE(INT16)MEM(y16,(N/32))[j:(j+remain2)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y16,remain2)[:];

         reciprocal(remain2,ws->y16,FPU_SET_W_BFLOAT|FPU_SET_M_ADDR,ws->y,ws->temp);

         y = (unsigned int)(&q[0]);

         // Reuse the input already in SCRATCH; maxima and reciprocal leave it intact.

         // Scale the group to INT16

         cnt3 = num_groups-j;
         cnt3 = MIN(cnt3,cnt2);

         > FPU.V.MAC(R=cnt3-1,N=GS,y=(int16 *)(ws->y2):GS*2,c=(float *)(ws->y):4,x1=(float *)(ws->x):GS*4);

         >DTYPE(INT16)MEM(y,N)[i:(i+remain)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y2,remain)[:]; 
      } 
   }
   >BARRIER; 
} 

//-----------------------------------------------------------------
// Attention scores: y[k]=scale*SUM(i=0..N-1) x1[i]*x2[k*x2_dim+i].
// This is primarily used by LLM's attention first stage.
// This operation is both computing and memory bound. Do it using
// dual HART to overlap memory and computing cycles.
// Below is the expected clock counts for computing and memory 
//    Computing clock = (N+N)*K + K = 2*N*K + K
//    Memory transfer clock = N+N*K
// Reference C/C++ implementation
//    See the matching attention dot-product reference kernel.
//-----------------------------------------------------------------

#define DOT_PRODUCT_BATCH  64

#define DOT_PRODUCT_BATCH2  32

typedef struct {
   float16_t   x1[DOT_PRODUCT_BATCH];
   float16_t   x2[DOT_PRODUCT_BATCH2][DOT_PRODUCT_BATCH];
   float       sum[DOT_PRODUCT_BATCH];
   float16_t   sum2[DOT_PRODUCT_BATCH];
} dot_product_ws;

typedef struct 
{
   int N;
   int K;
   float16_t *x1;
   float16_t *_x2;
   int _x2_dim;
   float16_t *_y;
   float scale;
} REQUEST_DOT_PRODUCT; 

// --------------------------------------------------------------------------
// llm_dot_product_exe
//
// Attention score operation: x1 is BF16 [N], x2 is BF16 [K][x2_dim],
// y is BF16 [K]; x2_dim is the row pitch in 16-bit elements, at least N.
// Intended formula for k=0..K-1:
//   y[k]=BF16_encode(scale*SUM(i=0..N-1) decode(x1[i])*decode(x2[k*x2_dim+i])).
// This is one query against K key rows; no softmax. Partial sums are FP32,
// with BF16 storage only after the last input chunk.
// Internal dual-hart REQUEST_DOT_PRODUCT worker. Harts split key rows near
// ceil(K/2); tiles contain up to 32 key rows and 64 channels. Each hart has
// its own SCRATCH half. The current pid==0 cnt2 expression does not subtract
// j on later key tiles; a short final tile on that hart needs care/padding.
// This comment describes the intended reduction, not a correction of that tail.
// --------------------------------------------------------------------------

static void llm_dot_product_exe(void *_p,int pid)
{
   int i,j,k,cnt,cnt2;
   uint32_t resp;
   dot_product_ws *ws=0;
   int sz;
   bool last;
   REQUEST_DOT_PRODUCT *req = (REQUEST_DOT_PRODUCT *)_p;
   uint32_t sum;
   uint32_t scale;
   uint32_t x1;
   uint32_t x2;
   uint32_t y,A,Afmt;

   if(pid==0) {
      ws = (dot_product_ws *)0;
   } else {
      ws = (dot_product_ws *)(SRAM_SIZE/2);
   }
   sz = (req->K+1)/2; // Each heart doing half of N

   if(sz > req->K)
      sz=req->K;

   for(j=(pid==0)?0:sz;j < ((pid==0)?sz:req->K);j+=DOT_PRODUCT_BATCH2)
   {
      cnt2 = (pid==0)?sz:req->K-j;
      if(cnt2 >= DOT_PRODUCT_BATCH2) {
         cnt2 = DOT_PRODUCT_BATCH2;
      }
      if(cnt2==0)
         break;

      for(i=0;i < req->N;i += DOT_PRODUCT_BATCH)
      {
         cnt = (req->N-i);
         if(cnt <= DOT_PRODUCT_BATCH) {
            last = true;
         }
         else
         {
            cnt = DOT_PRODUCT_BATCH;
            last = false;
         }
         > DTYPE(INT16)SCRATCH((uint32_t)ws->x1)[0:cnt-1] <= DTYPE(INT16)MEM((uint32_t)req->x1,req->N)[i:(i+cnt)-1];

         > DTYPE(INT16)SCRATCH((uint32_t)ws->x2,DOT_PRODUCT_BATCH2,DOT_PRODUCT_BATCH)[0:cnt2-1][0:cnt-1] <= DTYPE(INT16)MEM((uint32_t)req->_x2,req->K,req->_x2_dim)[j:j+cnt2-1][i:(i+cnt)-1];

         sum = (uint32_t)&ws->sum[0];
         scale = *((uint32_t *)&req->scale);
         x1 = (uint32_t)ws->x1;
         x2 = (uint32_t)(&ws->x2[0][0]);
         Afmt=((i==0)?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;

         y = last?(uint32_t)(&ws->sum2[0]):sum;
         
         A=(i==0)?0:sum;
  
         if(last)
         {
            >FPU.V.FMA(R=cnt2-1,N=cnt,y=(bfloat *)y:(last?2:4),c=(float)scale,x1=(bfloat *)x1,x2=(bfloat *)x2:(DOT_PRODUCT_BATCH*2),A=(Afmt)A:4);
         }
         else
         {
            >FPU.V.FMA(R=cnt2-1,N=cnt,y=(float *)y:(last?2:4),c=(float)scale,x1=(bfloat *)x1,x2=(bfloat *)x2:(DOT_PRODUCT_BATCH*2),A=(Afmt)A:4);
         }
         ztaTaskYield();  
      }
      >DTYPE(INT16)MEM((uint32_t)req->_y,((pid==0)?sz:req->K))[j:j+cnt2-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->sum2,cnt2)[0:cnt2-1];   
   } 
}

// --------------------------------------------------------------------------
// kernel_llm_dot_product_exe
//
// Attention score operation: x1 is BF16 [N], x2 is BF16 [K][x2_dim],
// y is BF16 [K]; x2_dim is the row pitch in 16-bit elements, at least N.
// Intended formula for k=0..K-1:
//   y[k]=BF16_encode(scale*SUM(i=0..N-1) decode(x1[i])*decode(x2[k*x2_dim+i])).
// This is one query against K key rows; no softmax. Partial sums are FP32,
// with BF16 storage only after the last input chunk.
// Public wrapper dispatches llm_dot_product_exe, then queues BARRIER.
// reqId is unused; caller owns buffers and waits before CPU reads results.
// See worker notes for its existing first-hart short-tile limitation.
// --------------------------------------------------------------------------

void kernel_llm_dot_product_exe(int reqId,int N,int K,float16_t *x1,float16_t *_x2,int _x2_dim,float16_t *_y,float scale)
{
   REQUEST_DOT_PRODUCT req;
   uint32_t resp;

   req.N = N;
   req.K = K;
   req.x1 = x1;
   req._x2 = _x2;
   req._x2_dim = _x2_dim;
   req._y = _y;
   req.scale = scale;
   
   ztaDualHartExecute(llm_dot_product_exe,&req);

   >BARRIER;  
}

//--------------------------------------------------------------------------
// Attention values: y[n]=SUM(k=0..K-1) x1[k]*x2[k*x2_dim+n].
// This is used by LLM's attention second stage after attention first stage
// and softmax.
// Reference C/C++ implementation
//    llm_ref.c:llm_ref_dot_product2_exe
//--------------------------------------------------------------------------

#define DOT_PRODUCT_K_BATCH 48

#define DOT_PRODUCT_N_BATCH 32

typedef struct {
   float16_t   sram_x1[DOT_PRODUCT_K_BATCH];
   float16_t   sram_x2[DOT_PRODUCT_N_BATCH][DOT_PRODUCT_K_BATCH];
   float16_t   temp[DOT_PRODUCT_K_BATCH][DOT_PRODUCT_N_BATCH];
   float       sram_sum[DOT_PRODUCT_N_BATCH];
   float16_t   sram_sum2[DOT_PRODUCT_N_BATCH];
   float16_t   temp2[16][DOT_PRODUCT_N_BATCH];
} dot_product2_ws;

typedef struct {
   int N;
   int _K;
   float16_t *x1;
   float16_t *x2;
   int x2_dim;
   float16_t *_y;
} REQUEST_DOT_PRODUCT2;

// --------------------------------------------------------------------------
// llm_dot_product2_exe
//
// Attention value reduction: x1 is BF16 [_K] attention weights, x2 is BF16
// [_K][x2_dim] with row pitch x2_dim>=N; y is BF16 [N].
// For n=0..N-1, intended formula:
//   y[n]=BF16_encode(SUM(k=0.._K-1) decode(x1[k])*decode(x2[k*x2_dim+n])).
// This multiplies probabilities by value rows; it does not perform softmax.
// FP32 partial sums are stored as BF16 only after the final reduction tile.
// Internal worker; harts split output channels, using up to 32 columns and
// 48 reduction terms per tile. PCORE memory is used for transposition, not
// integer dot-product arithmetic; FPU performs the reductions.
// N%8 is asserted. _K is rounded up to a multiple of 8, with no explicit
// zero-fill of extra terms in this function. Tail correctness requires the
// transfer/caller padding to supply safe zeros; arbitrary short tails are
// not handled by a software mask here.
// --------------------------------------------------------------------------

static void llm_dot_product2_exe(void *_p,int pid)
{
   int i,j,k,kk;
   uint32_t resp;
   int K;
   int cnt,cnt2,cnt3,cnt4;
   int sz;
   dot_product2_ws *ws;
   int max_y;
   bool last;
   REQUEST_DOT_PRODUCT2 *req = (REQUEST_DOT_PRODUCT2 *)_p;
   uint32_t sum,x1,x2;
   uint32_t y,A,Afmt;

   if(pid==0) {
      ws = (dot_product2_ws *)0;
   } else {
      ws = (dot_product2_ws *)(SRAM_SIZE/2);
   }

   assert((req->N%8)==0);

   sz = req->N/2; // Each heart doing half of N

   K = ((req->_K+7)/8)*8; // SUM operation requires multiple of 4 number of entries

   for(k=(pid==0)?0:sz;k < ((pid==0)?sz:req->N);k += DOT_PRODUCT_N_BATCH)
   {
      cnt2 = ((pid==0)?sz:req->N)-k;
      if(cnt2 > DOT_PRODUCT_N_BATCH)
         cnt2 = DOT_PRODUCT_N_BATCH;
      if(cnt2==0)
         break;
      
      for(j=0;j < K;j += DOT_PRODUCT_K_BATCH)
      {
         cnt = K-j;
         if(cnt <= DOT_PRODUCT_K_BATCH) {
            last = true;
         } else {
            last = false;
            cnt = DOT_PRODUCT_K_BATCH; 
         }

         // Transfer tensors from DDR to SRAM 

         > DTYPE(INT16)SCRATCH((uint32_t)ws->sram_x1,cnt)[0:cnt-1] <= DTYPE(INT16)MEM((uint32_t)req->x1,req->_K)[j:j+cnt-1];

         cnt3 = 4;
         cnt4 = (cnt+cnt3-1)/cnt3;

         > FOR(L=0:cnt4-1) FOR(I=0:cnt3-1) FOR(J=0:NUM_PCORE-1) FOR(K=0:cnt2/NUM_PCORE-1) DTYPE(INT16) PCORE[J].THREAD[I].llm_dotproduct::x[L][K] 
         > <= 
         > DTYPE(INT16)MEM((uint32_t)req->x2,req->_K,req->x2_dim)[j:j+cnt3*cnt4-1][k:k+cnt2-1];
         
         > FOR(J=0:cnt2/NUM_PCORE-1) FOR(L=0:cnt4-1) FOR(K=0:NUM_PCORE-1) FOR(I=0:cnt3-1) DTYPE(INT16)SCRATCH((uint32_t)ws->sram_x2,NUM_PCORE,DOT_PRODUCT_N_BATCH/NUM_PCORE,DOT_PRODUCT_K_BATCH/4,4)[K][J][L][I]
         > <=
         > LATEST FOR(K=0:cnt2/NUM_PCORE-1) FOR(L=0:cnt4-1) FOR(J=0:NUM_PCORE-1) FOR(I=0:cnt3-1) SCATTER DTYPE(INT16) PCORE[J].THREAD[I].llm_dotproduct::x[L][K];

         // Perform dot product 
         sum = (uint32_t)&ws->sram_sum[0];
         
         x2 = (uint32_t)&ws->sram_x2[0][0];
         
         x1 = (uint32_t)ws->sram_x1;

         Afmt=((j==0)?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;

         y = last?(uint32_t)(&ws->sram_sum2[0]):sum;

         A=(j==0)?0:sum;

         if(last)
         {
            >FPU.V.FMA(R=cnt2-1,N=cnt,y=(bfloat *)y:(last?2:4),x1=(bfloat *)x2:DOT_PRODUCT_K_BATCH*2,x2=(bfloat *)x1,A=(Afmt)A:4);
         }
         else
         {
            >FPU.V.FMA(R=cnt2-1,N=cnt,y=(float *)y:(last?2:4),x1=(bfloat *)x2:DOT_PRODUCT_K_BATCH*2,x2=(bfloat *)x1,A=(Afmt)A:4);
         }
         ztaTaskYield(); 
      }
      >DTYPE(INT16)MEM((uint32_t)req->_y,((pid==0)?sz:req->N))[k:k+cnt2-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->sram_sum2,DOT_PRODUCT_N_BATCH)[0:cnt2-1];   
   }
}

// --------------------------------------------------------------------------
// kernel_llm_dot_product2_exe
//
// Attention value reduction: x1 is BF16 [_K] attention weights, x2 is BF16
// [_K][x2_dim] with row pitch x2_dim>=N; y is BF16 [N].
// For n=0..N-1, intended formula:
//   y[n]=BF16_encode(SUM(k=0.._K-1) decode(x1[k])*decode(x2[k*x2_dim+n])).
// This multiplies probabilities by value rows; it does not perform softmax.
// FP32 partial sums are stored as BF16 only after the final reduction tile.
// Public wrapper fills REQUEST_DOT_PRODUCT2 and dispatches both harts.
// N%8 is required. See worker for the round-up-to-eight reduction-tail contract.
// reqId is unused; BARRIER orders work rather than waiting on the CPU.
// --------------------------------------------------------------------------

void kernel_llm_dot_product2_exe(int reqId,int N,int _K,float16_t *x1,float16_t *x2,int x2_dim,float16_t *_y)
{
   REQUEST_DOT_PRODUCT2 req;
   uint32_t resp;

   req.N = N;
   req._K = _K;
   req.x1 = x1;
   req.x2 = x2;
   req.x2_dim = x2_dim;
   req._y = _y;

   ztaDualHartExecute(llm_dot_product2_exe,&req);

   >BARRIER; 
}

//--------------------------------------------------------------------------
// Approximate cosine with Taylor expansion
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_llm_cosine_exe
//--------------------------------------------------------------------------

// Work space definiton for this kernel

#define COSINE_BATCH 512 

typedef struct{
   float    xin[COSINE_BATCH]; 
   float    x[COSINE_BATCH];
   float    x2[COSINE_BATCH];
   float    y[COSINE_BATCH];
   float    y2[COSINE_BATCH];
   float    tmp1[COSINE_BATCH];
   float    tmp2[COSINE_BATCH];
} ws_cosine;

// --------------------------------------------------------------------------
// kernel_llm_cosine_exe
//
// Inputs x[N] and output y[N] are contiguous DDR FP32; scale multiplies
// angles in radians. The kernel uses 512-element tiles. Define
//   wrap(z)=z-2*pi*floor(z/(2*pi)),
//   H(a)=-a+a^3/6-a^5/120+a^7/5040-a^9/362880.
// Constants are rounded FP32 approximations; H is evaluated in Horner form.
// For each i: theta=scale*x[i], a=abs(wrap(theta+pi)-pi)-pi/2;
//   y[i] ~= H(a) ~= cos(theta).
// The two ABS instructions fold the range before evaluating the polynomial.
// Output is separate from the scratch input; reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_cosine_exe(int reqId,int N,float *x,float scale,float *y)
{
   int i;
   int cnt;
   ws_cosine *ws=0;
   uint32_t resp;

   for(i=0;i < N;i += COSINE_BATCH) {
      cnt = N-i;
      if(cnt > COSINE_BATCH)
         cnt = COSINE_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->xin[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[2*i:2*i+2*cnt-1];
      
      // Calculate x=((x)mod2pi)−pi

      >FPU.V.MAC(N=cnt,y=(float *)ws->x,c=(float)scale,x1=(float *)ws->xin)...; // x = scale*x

      >FPU.V.MAC(N=cnt,y=(float *)ws->x,A=3.141592741,x1=(float *)ws->x)...; // x = x+pi

      >FPU.V.MAC.FLOOR(N=cnt,y=(float *)ws->tmp1,c=0.15915493667,x1=(float *)ws->x)...; // t1= floor(x/2pi)

      >FPU.V.MAC.ABS(N=cnt,y=(float *)ws->tmp2,A=(float *)ws->x,c=-6.28318548,x1=(float *)ws->tmp1)...; // t2 = x-t1*(2*pi)

      >FPU.V.MAC.ABS(N=cnt,y=(float *)ws->x,A=(float *)ws->tmp2,c=-3.14159274)...; // x = t2-pi 
      
      // Now approximate with Taylor expresion
      
      >FPU.V.MAC(N=cnt,y=(float *)ws->x,A=-1.57079637,x1=(float *)ws->x)...; // x = x-pi/2

      >FPU.V.MAC(N=cnt,y=(float *)ws->x2,x1=(float *)ws->x,x2=(float *)ws->x)...; // x2 = x*x

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.000198412701,C=-0.0000027557301,x1=(float *)ws->x2)...; // y= 1/5040 + x2*(-1/362880)

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=-0.0083333338,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y= -1/120 + x2*y

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.166666672,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y=1/6 + (x2*y)

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=-1.0,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y=-1 + x2*y

      >FPU.V.MAC(N=cnt,y=(float *)ws->y2,x1=(float *)ws->x,x2=(float *)ws->y); // y = y*x

      >DTYPE(INT16)MEM((uint32_t)y,2*N)[2*i:2*i+2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->y2[0]),2*cnt)[0:2*cnt-1];   
      
   }
   >BARRIER;  
}

// --------------------------------------------------------------------------
// kernel_llm_sine_exe
//
// Inputs x[N] and output y[N] are contiguous DDR FP32; scale multiplies
// angles in radians. The kernel uses 512-element tiles. Define
//   wrap(z)=z-2*pi*floor(z/(2*pi)),
//   H(a)=-a+a^3/6-a^5/120+a^7/5040-a^9/362880.
// Constants are rounded FP32 approximations; H is evaluated in Horner form.
// For each i: theta=scale*x[i], a=abs(wrap(3*pi/2-theta)-pi)-pi/2;
//   y[i] ~= H(a) ~= sin(theta).
// The phase shift turns the same folded polynomial into sine. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_sine_exe(int reqId,int N,float *x,float scale,float *y)
{
   int i;
   int cnt;
   ws_cosine *ws=0;
   uint32_t resp;

   for(i=0;i < N;i += COSINE_BATCH) {
      cnt = N-i;
      if(cnt > COSINE_BATCH)
         cnt = COSINE_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->xin[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[2*i:2*i+2*cnt-1];

      // Calculate x=((x)mod2π)−π
  
      >FPU.V.MAC(N=cnt,y=(float *)ws->x,C=(float)scale,x1=(float *)ws->xin)...; // x = scale*x

      >FPU.V.MAC(N=cnt,y=(float *)ws->x,A=4.712389,c=-1.0,x1=(float *)ws->x)...; // x = 1.5pi-x;

      >FPU.V.MAC.FLOOR(N=cnt,y=(float *)ws->tmp1,c=0.159154937,x1=(float *)ws->x)...; // t1= floor(x/2pi)

      >FPU.V.MAC.ABS(N=cnt,y=(float *)ws->tmp2,A=(float *)ws->x,c=-6.28318548,x1=(float *)ws->tmp1)...; // t2 = x-t1*(2*pi)

      >FPU.V.MAC.ABS(N=cnt,y=(float *)ws->x,A=(float *)ws->tmp2,c=-3.14159274)...; // x = t2-pi
  
      // Not approximate with Taylor expresion
  
      >FPU.V.MAC(N=cnt,y=(float *)ws->x,A=-1.5707964,x1=(float *)ws->x)...; // x = x-pi/2

      >FPU.V.MAC(N=cnt,y=(float *)ws->x2,x1=(float *)ws->x,x2=(float *)ws->x)...; // x2 = x*x;

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.000198412701,c=-0.000002755730,x1=(float *)ws->x2)...; // y= 1/5040 + x2*(-1/362880)

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=-0.0083333338,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y= -1/120 + x2*y

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.166666672,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y=1/6 + (x2*y)

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=-1.0,x1=(float *)ws->x2,x2=(float *)ws->y)...; // y=-1 + x2*y
      
      >FPU.V.MAC(N=cnt,y=ws->y2,x1=(float *)ws->x,x2=(float *)ws->y); // y = y*x

      >DTYPE(INT16)MEM((uint32_t)y,2*N)[2*i:2*i+2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->y2[0]),2*cnt)[0:2*cnt-1];   
   }
   >BARRIER;  
}

//--------------------------------------------------------------------------
// Approximate y=EXP(x)
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_llm_exp_exe
//--------------------------------------------------------------------------

#define EXP_BATCH 128

typedef struct{
   float    x[EXP_BATCH];
   float    y[EXP_BATCH];
   float    tmp1[EXP_BATCH];
   float    tmp2[EXP_BATCH];
   float    tmp3[EXP_BATCH];
} ws_exp;

// --------------------------------------------------------------------------
// kernel_llm_exp_exe
//
// Elementwise FP32 DDR exponential: y[i] ~= exp(x[i]), i=0..N-1.
// Loads up to EXP_BATCH=128 values into SCRATCH and calls exponent with bias=0.
// Uses that helper's range reduction and degree-six polynomial; no CPU expf.
// Input is preserved in DDR; the helper overwrites only the SCRATCH copy.
// reqId is unused. Queues BARRIER before returning.
// --------------------------------------------------------------------------

void kernel_llm_exp_exe(int reqId,int N,float *x,float *y)
{
   int i;
   int cnt;
   ws_exp *ws=0;
   uint32_t resp;

   for(i=0;i < N;i += EXP_BATCH) {
      cnt = N-i;
      if(cnt > EXP_BATCH)
         cnt = EXP_BATCH;
      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[2*i:2*i+2*cnt-1];

      exponent(cnt,
               ws->x,
               ws->y,
               ws->tmp1,
               ws->tmp2,
               ws->tmp3,
               0.0f,
               2);
  
      >DTYPE(INT16)MEM((uint32_t)y,2*N)[2*i:2*i+2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->y[0]),2*cnt)[0:2*cnt-1];   
      
   }
   >BARRIER;  
}

//--------------------------------------------------------------------------
// Kernel to accelerate SwigGLU operation
// This is used as LLM's activation function
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_SwiGLU_exp_exe
//--------------------------------------------------------------------------  

#define SWIGLU_BATCH  512

typedef struct
{
   float    hb[SWIGLU_BATCH];
   float    hb2[SWIGLU_BATCH];
   float    tmp1[SWIGLU_BATCH];
   float    tmp2[SWIGLU_BATCH];
   float    tmp3[SWIGLU_BATCH];
   float    tmp4[SWIGLU_BATCH];
   float    tmp5[SWIGLU_BATCH];
} swiglu_ws;

// --------------------------------------------------------------------------
// kernel_llm_SwiGLU_exe
//
// In-place SwiGLU on contiguous BF16 hb[N], using BF16 hb2[N].
// Let a[i]=original hb[i], b[i]=hb2[i], i=0..N-1:
//   hb[i] = a[i]*sigmoid(a[i])*b[i] = a[i]*b[i]/(1+exp(-a[i])).
// hb2 is read-only in this implementation. Intermediate calculations are FP32;
// exponent(-a,bias=1) and reciprocal approximate the denominator/inverse.
// Final output uses BF16. Tiles hold at most 512 elements; reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_SwiGLU_exe(int reqId,float16_t *hb,float16_t *hb2,int N)
{ 
   int i,cnt;
   swiglu_ws *ws=0;
   uint32_t resp;

   for(i=0;i < N;i += SWIGLU_BATCH) {
      cnt = N-i;
      if(cnt > SWIGLU_BATCH)
         cnt = SWIGLU_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->hb[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)hb,N)[i:i+cnt-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->hb2[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)hb2,N)[i:i+cnt-1];

      >FPU.V.MAC(N=cnt,y=(float *)ws->tmp1,c=-1.0,x1=(bfloat *)ws->hb); // tmp1 = -hb

      // tmp5 = expf(tmp1)
      exponent(cnt,
               ws->tmp1, // x
               ws->tmp5, // y
               ws->tmp2,
               ws->tmp3,
               ws->tmp4,
               1.0f,
               2);

      reciprocal(cnt,ws->tmp5,FPU_SET_W_FP32|FPU_SET_M_ADDR,ws->tmp3,ws->tmp2); // tmp3 = 1/tmp1

      > BARRIER;

      >FPU.V.MAC(N=cnt,y=(float *)ws->tmp1,x1=(float *)ws->tmp3,x2=(bfloat *)ws->hb)...; // tmp1 = tmp3 * hb

      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->hb,x1=(float *)ws->tmp1,x2=(bfloat *)ws->hb2); // hb = tmp1 * hb2

      > BARRIER;

      >DTYPE(INT16)MEM((uint32_t)hb,N)[i:i+cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->hb[0]),cnt)[0:cnt-1];   

      > BARRIER;
   }
   >BARRIER; 
}

// --------------------------------------------------------------------------
// kernel_llm_f32_SwiGLU_exe
//
// In-place SwiGLU on contiguous FP32 hb[N], using FP32 hb2[N].
// Let a[i]=original hb[i], b[i]=hb2[i], i=0..N-1:
//   hb[i] = a[i]*sigmoid(a[i])*b[i] = a[i]*b[i]/(1+exp(-a[i])).
// hb2 is read-only in this implementation. Intermediate calculations are FP32;
// exponent(-a,bias=1) and reciprocal approximate the denominator/inverse.
// Final output uses FP32. Tiles hold at most 512 elements; reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_f32_SwiGLU_exe(int reqId,float *hb,float *hb2,int N)
{ 
   int i,cnt;
   swiglu_ws *ws=0;
   uint32_t resp;

   for(i=0;i < N;i += SWIGLU_BATCH,hb += SWIGLU_BATCH,hb2 += SWIGLU_BATCH) {
      cnt = N-i;
      if(cnt > SWIGLU_BATCH)
         cnt = SWIGLU_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->hb[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)hb)[0:2*cnt-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->hb2[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)hb2)[0:2*cnt-1];

      >FPU.V.MAC(N=cnt,y=(float *)ws->tmp1,c=-1.0,x1=(float *)ws->hb); // tmp1 = -hb

      // tmp5 = expf(tmp1)
      exponent(cnt,
               ws->tmp1, // x
               ws->tmp5, // y
               ws->tmp2,
               ws->tmp3,
               ws->tmp4,
               1.0f,
               2);

      reciprocal(cnt,ws->tmp5,FPU_SET_W_FP32|FPU_SET_M_ADDR,ws->tmp3,ws->tmp2); // tmp3 = 1/tmp1
      
      > BARRIER;

      >FPU.V.MAC(N=cnt,y=(float *)ws->tmp1,x1=(float *)ws->tmp3,x2=(float *)ws->hb)...; // tmp1 = tmp3 * hb

      >FPU.V.MAC(N=cnt,y=(float *)ws->hb,x1=(float *)ws->tmp1,x2=(float *)ws->hb2); // hb = tmp1 * hb2

      > BARRIER;

      >DTYPE(INT16)MEM((uint32_t)hb)[0:2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->hb[0]),2*cnt)[0:2*cnt-1];   

      > BARRIER;
   }
   >BARRIER; 
}

//--------------------------------------------------------------------------
// Kernel to accelerate softmax 
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_softmax_exe 
//--------------------------------------------------------------------------

#define SOFTMAX_BATCH  1024 

typedef struct
{
   float    x[SOFTMAX_BATCH+32];
   float    tmp1[SOFTMAX_BATCH+32];
   float    tmp2[SOFTMAX_BATCH+8+32];
   float    tmp3[SOFTMAX_BATCH+32];
   float    tmp4[SOFTMAX_BATCH+32];
   float    tmp5[SOFTMAX_BATCH+32];
   float    sum;
   float    max;
   float    scale;
   float    temp;
} softmax_ws; 

// --------------------------------------------------------------------------
// kernel_llm_softmax_exe
//
// In-place softmax over one contiguous BF16 row x[N]. For i=0..N-1:
//   m=MAX(j=0..N-1) original_x[j]
//   e[i]=exp(original_x[i]-m)
//   x[i]=e[i]/SUM(j=0..N-1) e[j].
// Subtraction of m stabilizes the exponential. exponent and reciprocal supply
// approximations; finite-precision results need not sum to exactly one.
// Requires 0<N<=1024. Reductions round up to four and explicitly pad maxima
// with a negative sentinel and sums with zeros. Uses a persistent malloc'ed
// FP32 DDR exponential buffer that can grow between calls. This static buffer
// is shared, so overlapping invocations must be serialized. Output is BF16.
// --------------------------------------------------------------------------

void kernel_llm_softmax_exe(float16_t *x,int N)
{
   int i;
   int cnt,cnt2;
   uint32_t resp;
   softmax_ws *ws=0;
   softmax_ws *ws2;
   float max_val2;
   float scale;
   static float *scratch=0;
   static int scratch_N=0;

   assert(N<=SOFTMAX_BATCH);
   if(!scratch || scratch_N < N) {
      
      // We need some memory for intermediate results

      if(scratch)
         free(scratch);
      scratch = (float *)malloc(N*sizeof(float));
      scratch_N = N;
   }
   
   // First find the max value
   
   for(i=0;i < N;i += SOFTMAX_BATCH) {
      cnt = N-i;
      if(cnt > SOFTMAX_BATCH)
         cnt = SOFTMAX_BATCH;
      cnt2 = ((cnt+3)/4)*4;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];
      
      > DTYPE(INT16)SCRATCH(((uint32_t)&ws->x[0])+2*cnt,8)[:] <= INT16(0xff7f);
      
      // Find the maximum value. 
      // A parameter of FPU.MAX is used to chain the FPU.MAX results together. Max from one batch passed to next batch

      if(i==0) {
         >FPU.V.MAX(N=cnt2,y=(float *)&ws->max,x=(bfloat *)ws->x);
      } else {
         >FPU.V.MAX(N=cnt2,A=(float *)&ws->max,y=(float *)&ws->max,x=(bfloat *)ws->x);
      }
      >BARRIER;
   }

   for(i=0;i < N;i += SOFTMAX_BATCH) {
      cnt = N-i;
      if(cnt > SOFTMAX_BATCH)
         cnt = SOFTMAX_BATCH;
      cnt2 = ((cnt+3)/4)*4;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];

      // temp1 = x - max
      >FPU.V.MAC(N=cnt,y=(float *)ws->tmp1,A=(bfloat *)ws->x,c=(float *)&ws->max,x1=-1.0);
      
      // tmp2 = expf(tmp1)
      exponent(cnt,
               ws->tmp1,
               ws->tmp2,
               ws->tmp3,
               ws->tmp4,
               ws->tmp5,
               0.0f,
               2); 

      > DTYPE(INT16)SCRATCH(((uint32_t)&ws->tmp2[0])+4*cnt,16)[:] <= INT16(0);

      // Take the sum 
      // A parameter of FPU.SUM is used to chain the FPU.SUM results together. Sum from one batch is passed to next batch

      if(i==0) {
         >FPU.V.SUM(N=cnt2,y=(float *)&ws->sum,x=(float *)ws->tmp2);
      } else {
         >FPU.V.SUM(N=cnt2,y=(float *)&ws->sum,x=(float *)ws->tmp2,A=(float *)&ws->sum);
      }
      >DTYPE(INT16)MEM((uint32_t)scratch,2*N)[2*i:2*i+2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->tmp2[0]),2*cnt)[0:2*cnt-1];   

      > BARRIER; 
   }

   // Calculate final results

   reciprocal(1,&ws->sum,FPU_SET_W_FP32|FPU_SET_M_ADDR,&ws->scale,&ws->temp);

   for(i=0;i < N;i += SOFTMAX_BATCH) {
      cnt = N-i;
      if(cnt > SOFTMAX_BATCH)
         cnt = SOFTMAX_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)scratch,2*N)[2*i:2*i+2*cnt-1];

      // temp1 = x - max_val
      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->tmp1,C=(float *)&ws->scale,x1=(float *)ws->x);
      
      >DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->tmp1[0]),cnt)[0:cnt-1];   

      > BARRIER; 
   }
   >BARRIER;  
}

// --------------------------------------------------------------------------
// kernel_llm_f32_softmax_exe
//
// In-place softmax over one contiguous FP32 row x[N]. For i=0..N-1:
//   m=MAX(j=0..N-1) original_x[j]
//   e[i]=exp(original_x[i]-m)
//   x[i]=e[i]/SUM(j=0..N-1) e[j].
// Subtraction of m stabilizes the exponential. exponent and reciprocal supply
// approximations; finite-precision results need not sum to exactly one.
// Asserts 0<N<=1024 and N%4==0. Keeps the full row and exponentials in SCRATCH;
// one DDR input read and output write, without heap allocation. Output is FP32.
// --------------------------------------------------------------------------

void kernel_llm_f32_softmax_exe(float *x,int N)
{
   softmax_ws *ws=0;

   assert(N > 0 && (N%4)==0);
   assert(N<=SOFTMAX_BATCH);
   assert(sizeof(softmax_ws) <= SRAM_SIZE);

   // The complete row fits in SCRATCH. Load it once and keep the input and
   // exponentials here until normalization is finished; no DDR temporary.
   > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],2*N)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[:];

   >FPU.V.MAX(N=N,y=(float *)&ws->max,x=(float *)ws->x);

   >BARRIER;

   // tmp1 = x - max. Preserve the existing exponential approximation.
   >FPU.V.MAC(N=N,y=(float *)ws->tmp1,A=(float *)ws->x,c=(float *)&ws->max,x1=-1.0);

   exponent(N,
            ws->tmp1,
            ws->tmp2,
            ws->tmp3,
            ws->tmp4,
            ws->tmp5,
            0.0f,
            2);

   >BARRIER;

   // Retain the reduction padding used by the original kernel.
   > DTYPE(INT16)SCRATCH(((uint32_t)&ws->tmp2[0])+4*N,16)[:] <= INT16(0);

   >FPU.V.SUM(N=N,y=(float *)&ws->sum,x=(float *)ws->tmp2);

   >BARRIER;

   reciprocal(1,&ws->sum,FPU_SET_W_FP32|FPU_SET_M_ADDR,&ws->scale,&ws->temp);

   >BARRIER;

   // Read exponentials directly from SCRATCH instead of reloading from DDR.
   >FPU.V.MAC(N=N,y=(float *)ws->tmp1,C=(float *)&ws->scale,x1=(float *)ws->tmp2);

   >BARRIER;

   >DTYPE(INT16)MEM((uint32_t)x,2*N)[:] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->tmp1[0]),2*N)[:];

   >BARRIER;
}

//--------------------------------------------------------------------------
// Kernel to accelerate RMSNorm stage of LLM
// RMSNorm is a lightweight normalization used in modern LLMs to stabilize 
// training and improve 
// performance compared to LayerNorm
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_llm_rms_exe 
//--------------------------------------------------------------------------

// Work space definition for this kernel

#define RMS_BATCH  512

typedef struct
{
   float    x2[RMS_BATCH+8];
   float    x[RMS_BATCH+8];
   float    o[RMS_BATCH];
   float    w[RMS_BATCH];
   float    sum;
   float    ss;
   float    ss2;
   float    tmp1;
   float    tmp2;
} rms_ws;

// --------------------------------------------------------------------------
// kernel_llm_rms_exe
//
// RMSNorm of one vector: x[N] is IEEE FP16 if x_is_fp16, otherwise BF16;
// w[N] is FP32, output o[N] is BF16 in either case. For i=0..N-1:
//   v=N_reciprocal*SUM(j=0..N-1) decode(x[j])^2 + 1e-5
//   o[i]=BF16_encode(w[i]*decode(x[i])/sqrt(v)).
// Supply N_reciprocal=1/N. Mean is NOT subtracted; there is no bias term.
// FP32 sum is accumulated in 512-element chunks, followed by invsqrt.
// The reduction rounds its last read to four values without explicit zero-fill;
// use N divisible by four for unpadded arrays. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_rms_exe(int reqId,int N,float N_reciprocal,float16_t *x,bool x_is_fp16,float16_t *o,float *w)
{
   int i;
   int cnt;
   uint32_t resp;
   rms_ws *ws=0;
   rms_ws *ws2;
   float ss,ss2;
   int diff;
   uint32_t xfmt;

   xfmt = ((x_is_fp16)?FPU_SET_W_FP16:FPU_SET_W_BFLOAT)|FPU_SET_M_ADDR;
   for(i=0;i < N;i += RMS_BATCH) {
      cnt = N-i;
      cnt = ((cnt+3)/4)*4;
      if(cnt > RMS_BATCH)
         cnt = RMS_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];

      if(i==0) {
         >FPU.V.FMA(N=cnt,y=(float *)&ws->sum,x1=(xfmt)ws->x,x2=(xfmt)ws->x,A=0.0);
      } else {
         >FPU.V.FMA(N=cnt,y=(float *)&ws->sum,x1=(xfmt)ws->x,x2=(xfmt)ws->x,A=(float *)&ws->sum);
      }
   }

   >FPU.MAC(N=1,y=(float *)&ws->ss,C=(float)N_reciprocal,x1=(float *)(&ws->sum))...;

   >FPU.MAC(N=1,a=1e-5,y=(float *)&ws->ss,x1=(float *)(&ws->ss));

   invsqrt(1,(float *)&ws->ss,(float *)&ws->ss2,(float *)&ws->tmp1,(float *)&ws->tmp2);

   for(i=0;i < N;i += RMS_BATCH) {
      cnt = N-i;
      if(cnt > RMS_BATCH)
         cnt = RMS_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->w[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)w,2*N)[2*i:2*i+2*cnt-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];

      // o[j] = weight[j] * (ss * x[j]);

      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->o,c=(float *)&ws->ss2,x1=(xfmt)ws->x,x2=(float *)ws->w);

      >DTYPE(INT16)MEM((uint32_t)o,N)[i:i+cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->o[0]),cnt)[0:cnt-1];   

   }
   >BARRIER; 
}

//--------------------------------------------------------------------------
// FP32 LayerNorm: normalize each token across its N channels.
// x[tokens][N], o[tokens][N], w[N] (gamma), b[N] (beta) are all FP32.
// N_reciprocal must be 1.0f/N. Pass epsilon from the vision model.
// Each token has its own mean and variance; w and b are shared across tokens.
// mean[t] = sum(j=0..N-1) x[t][j] / N.
// variance[t] = sum(j=0..N-1) (x[t][j]-mean[t])^2 / N.
// o[t][j] = (x[t][j]-mean[t]) / sqrt(variance[t]+epsilon) * w[j] + b[j].
// Load w and b into SCRATCH once, then reuse them for all tokens.
//--------------------------------------------------------------------------

#define LLM_LAYER_NORM_BATCH 1024

typedef struct
{
   float x[LLM_LAYER_NORM_BATCH];
   float w[LLM_LAYER_NORM_BATCH];
   float b[LLM_LAYER_NORM_BATCH];
   float y[32];
   float tmp1;
   float tmp2;
   float mean;
   float ss;
   float ss_mean;
   float ss_mean2;
}layer_norm_ws;

// --------------------------------------------------------------------------
// kernel_llm_layer_norm_exe
//
// FP32 LayerNorm of contiguous x[tokens][N] into o[tokens][N].
// w[N] is gamma and b[N] is beta, shared by all tokens; both are required.
// Supply N_reciprocal=1/N and the model's positive epsilon. For each token t:
//   mu[t]=(1/N)*SUM(j=0..N-1) x[t,j]
//   var[t]=(1/N)*SUM(j=0..N-1) (x[t,j]-mu[t])^2
//   o[t,j]=w[j]*(x[t,j]-mu[t])/sqrt(var[t]+epsilon)+b[j].
// This is population variance (divide by N, not N-1). Internally ws->mean
// stores -mu for the centering MAC. Weight/bias are loaded once and reused.
// N<=1024 is asserted; use positive widths compatible with FPU reductions.
// reqId is unused. Output and all arithmetic here are FP32.
// --------------------------------------------------------------------------

void kernel_llm_layer_norm_exe(int reqId,int tokens,int N,float N_reciprocal,
                                 const float *x,float *o,const float *w,
                                 const float *b,float epsilon) {
   layer_norm_ws *ws2 = (layer_norm_ws *)0x40000000;
   layer_norm_ws *ws = (layer_norm_ws *)0;
   float f=-N_reciprocal;

   assert(N <= LLM_LAYER_NORM_BATCH);

   >DTYPE(INT16)SCRATCH((uint32_t)ws->w,2*N)[:] <= DTYPE(INT16)MEM((uint32_t)w,2*N)[:]; 
   >DTYPE(INT16)SCRATCH((uint32_t)ws->b,2*N)[:] <= DTYPE(INT16)MEM((uint32_t)b,2*N)[:]; 
   >BARRIER; 

   for (int t = 0; t < tokens; t++) {
      const float *x_row = x + (size_t)t * N;
      float *o_row = o + (size_t)t * N;

      >DTYPE(INT16)SCRATCH((uint32_t)ws->x,2*N)[:] <= DTYPE(INT16)MEM((uint32_t)x_row,2*N)[:]; 

      >FPU.V.FMA(N=N,y=(float *)&ws->y,x1=(float *)ws->x,A=(float)0.0);

      >FPU.V.MAC(N=1,y=(float *)&ws->mean,x1=(float *)&ws->y,c=(float)f);

      >FPU.V.MAC(N=N,y=(float *)ws->x,A=(float *)ws->x,C=(float *)&ws->mean);

      >FPU.V.FMA(N=N,y=(float *)&ws->ss,A=(float)0.0,x1=(float *)ws->x,x2=(float *)ws->x);

      >FPU.MAC(N=1,y=(float *)&ws->ss_mean,A=(float)epsilon,x1=(float *)&ws->ss,c=(float)N_reciprocal);

      invsqrt(1,&ws->ss_mean,&ws->ss_mean2,&ws->tmp1,&ws->tmp2); 

      >FPU.V.MAC(N=N,y=(float *)ws->x,A=(float *)ws->b,x1=(float *)ws->x,x2=(float *)ws->w,C=(float *)&ws->ss_mean2);

      >BARRIER;

      >DTYPE(INT16)MEM((uint32_t)o_row,2*N)[:] <= DTYPE(INT16)SCRATCH((uint32_t)ws->x,2*N)[:];

      >BARRIER; 
   } 
   >BARRIER;
}

//--------------------------------------------------------------------------
// Kernel to accelerate LLM's RoPE operation
// It is the method most modern LLMs use to represent token positions inside 
// transformers.
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_llm_rope_exe 
//-------------------------------------------------------------------------- 

#define ROPE_BATCH 512

typedef struct
{
   float    fcr[ROPE_BATCH]; 
   float    fci[ROPE_BATCH];
   float    v[2*ROPE_BATCH];
   float    v0[ROPE_BATCH];
   float    v1[ROPE_BATCH];
   float    y[2*ROPE_BATCH];
   float    y0[ROPE_BATCH];
   float    y1[ROPE_BATCH];
} rope_ws;

// --------------------------------------------------------------------------
// kernel_llm_rope_exe
//
// Rotate N adjacent pairs. v and y are BF16 arrays of 2*N elements;
// fcr[N] and fci[N] are FP32 cosine/sine coefficients supplied by the caller.
// For pair i=0..N-1, a=decode(v[2*i]), b=decode(v[2*i+1]):
//   y[2*i]   = BF16_encode(a*fcr[i]-b*fci[i])
//   y[2*i+1] = BF16_encode(a*fci[i]+b*fcr[i]).
// Equivalent complex multiplication (a+i*b)*(fcr+i*fci). N counts pairs,
// not scalar elements. No frequency/position generation is performed here.
// Deinterleave in SCRATCH, calculate FP32 products, store BF16 and interleave.
// reqId is unused; tiles contain at most 512 pairs.
// --------------------------------------------------------------------------

void kernel_llm_rope_exe(
   int reqId,
   int N,
   float *fcr,
   float *fci,
   float16_t *v,
   float16_t *y
)
{
   int i,cnt;
   uint32_t resp;
   rope_ws *ws=0;

   for(i=0;i < N;i += ROPE_BATCH)
   {
      cnt = N-i;
      if(cnt > ROPE_BATCH)
         cnt = ROPE_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->fcr[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)fcr,2*N)[2*i:2*i+2*cnt-1];
      
      > DTYPE(INT16)SCRATCH((uint32_t)&ws->fci[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)fci,2*N)[2*i:2*i+2*cnt-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->v[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)v,2*N)[2*i:2*i+2*cnt-1];

      // v0[N] = v[N][0]

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->v0[0],cnt)[:] <= DTYPE(INT16)SCRATCH((uint32_t)&ws->v[0],cnt,2,1)[:][0][:];

      // v1[N] = v[N][1]

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->v1[0],cnt)[:] <= DTYPE(INT16)SCRATCH((uint32_t)&ws->v[0],cnt,2,1)[:][1][:];

      >FPU.V.MAC(N=cnt,y=(float *)ws->y0,x1=(bfloat *)ws->v0,x2=(float *)ws->fcr)...; // y0[N]=v0[N]*fcr[N]

      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->y0,A=(float *)ws->y0,c=-1.0,x1=(bfloat *)ws->v1,x2=(float *)ws->fci)...; // y0[N]=y0[N]-v1[N]*fci[N]

      >FPU.V.MAC(N=cnt,y=(float *)ws->y1,x1=(bfloat *)ws->v0,x2=(float *)ws->fci)...; // y1[N]=v0[N]*fci[N]

      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->y1,A=(float *)ws->y1,x1=(bfloat *)ws->v1,x2=(float *)ws->fcr); // y1[N]=y1[N]+v1[N]*fcr[N]

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->y[0],cnt,2,1)[:][0][:] <= DTYPE(INT16)SCRATCH((uint32_t)&ws->y0[0],cnt)[:];
      
      > DTYPE(INT16)SCRATCH((uint32_t)&ws->y[0],cnt,2,1)[:][1][:] <= DTYPE(INT16)SCRATCH((uint32_t)&ws->y1[0],cnt)[:];

      >DTYPE(INT16)MEM((uint32_t)y,2*N)[2*i:2*i+2*cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->y[0]),2*cnt)[:];          
   }
   >BARRIER; 
}

//-------------------------------------------------------------------------- 
// Kernel to accelerate LLM RESIDUAL operation
// Why residuals matter?
//    Prevent vanishing gradients
//    Allow deep models to train
//    Stabilize attention and FFN layers
//    Make it easier to add small updates to big representations
// Reference C/C++ implementation
//     llm_ref.c:kernel_ref_llm_residual_exe
//--------------------------------------------------------------------------

#define RESIDUAL_BATCH 128 

typedef struct 
{
   float    x[RESIDUAL_BATCH];
   float    xb[RESIDUAL_BATCH];
} residual_ws;

// --------------------------------------------------------------------------
// kernel_llm_residual_exe
//
// Elementwise residual addition over N DDR values:
//   y[i]=BF16_encode(decode_x(x[i])+BF16_decode(xb[i])), i=0..N-1.
// x_is_fp16 selects IEEE FP16 versus BF16 for x only; xb and y are always BF16.
// Uses FP32 FPU math and 128-element tiles. Equal-address in-place output can
// reuse a loaded input tile; arbitrary partially overlapping buffers are not
// an API guarantee. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_residual_exe(
   int reqId,
   int N,
   float16_t *x,
   bool x_is_fp16,
   float16_t *y,
   float16_t *xb
   )
{
   int i,cnt;
   uint32_t resp;
   residual_ws *ws=0;
   uint32_t xfmt;

   xfmt = ((x_is_fp16)?FPU_SET_W_FP16:FPU_SET_W_BFLOAT)|FPU_SET_M_ADDR;

   for(i=0;i < N;i += RESIDUAL_BATCH)
   {
      cnt = N-i;
      if(cnt > RESIDUAL_BATCH)
         cnt = RESIDUAL_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->xb[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)xb,N)[i:i+cnt-1];

      >FPU.V.MAC(N=cnt,y=(bfloat *)ws->x,A=(xfmt)ws->x,x1=(bfloat *)ws->xb);

      >DTYPE(INT16)MEM((uint32_t)y,N)[i:i+cnt-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->x[0]),cnt)[0:cnt-1];   
   }
   >BARRIER; 
}

// --------------------------------------------------------------------------
// kernel_llm_f32_residual_exe
//
// FP32 residual addition: y[i]=x[i]+xb[i], i=0..N-1.
// All three DDR arrays contain N contiguous FP32 elements. The two inputs
// are read-only unless y aliases one of them exactly. Uses 128-element SCRATCH
// tiles, with barriers around writeback. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_f32_residual_exe(
   int reqId,
   int N,
   const float *x,
   float *y,
   const float *xb
   )
{
   int i,cnt;
   uint32_t resp;
   residual_ws *ws=0;

   for(i=0;i < N;i += RESIDUAL_BATCH)
   {
      cnt = N-i;
      if(cnt > RESIDUAL_BATCH)
         cnt = RESIDUAL_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,2*N)[2*i:2*(i+cnt)-1];

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->xb[0],2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)xb,2*N)[2*i:2*(i+cnt)-1];

      >FPU.V.MAC(N=cnt,y=(float *)ws->x,A=(float *)ws->x,x1=(float *)ws->xb);

      > BARRIER;

      >DTYPE(INT16)MEM((uint32_t)y,2*N)[2*i:2*(i+cnt)-1] <= DTYPE(INT16)SCRATCH(((uint32_t)&ws->x[0]),2*cnt)[0:2*cnt-1];   

      > BARRIER; 
   }
   >BARRIER; 
}

#define GELU_MAX_BATCH 512

//------------------------------------------------------------------------
// FP32 GELU for the SigLIP vision encoder, using its tanh approximation.
// x contains N contiguous FP32 values and is updated in place.
// N is the total element count (tokens * FFN width for vision).
// GELU(x) ~= 0.5*x*(1+tanh(sqrt(2/pi)*(x+0.044715*x^3))).
// The implementation uses the branch-free equivalent:
//   u=abs(x), a=-2*sqrt(2/pi)*u*(1+0.044715*u*u), e=exp(a),
//   GELU(x) ~= 0.5*x + 0.5*u - u*e/(1+e).
// a<=0 avoids a positive exponential argument for finite, ordinary inputs.
// exponent() and reciprocal() supply the existing approximations. Quantizing
// the result remains a separate kernel call; this kernel only writes FP32.
//------------------------------------------------------------------------

typedef struct {
   float x[GELU_MAX_BATCH];
   float u[GELU_MAX_BATCH];
   float a[GELU_MAX_BATCH];
   float e[GELU_MAX_BATCH];
   float e1[GELU_MAX_BATCH];
   float r[GELU_MAX_BATCH];
   float y[GELU_MAX_BATCH];
   float tmp1[GELU_MAX_BATCH];
   float tmp2[GELU_MAX_BATCH];
   float tmp3[GELU_MAX_BATCH];
} gelu_ws;

// --------------------------------------------------------------------------
// kernel_llm_f32_gelu_exe
//
// In-place FP32 approximate GELU on x[N], in tiles of at most 512.
// For original z=x[i], target tanh approximation is
//   GELU(z) ~= 0.5*z*(1+tanh(sqrt(2/pi)*(z+0.044715*z^3))).
// Actual equivalent evaluation: u=abs(z), a=-1.5957691216*u*(1+0.044715*u^2),
//   e=exp(a), result=0.5*z+0.5*u-u*e/(1+e).
// exponent and reciprocal implement approximations to exp and division.
// For ordinary finite inputs a<=0, avoiding a large positive exponential.
// No quantization follows inside this kernel.
// --------------------------------------------------------------------------

void kernel_llm_f32_gelu_exe(float *x,int N) {
   int i,sz;
   gelu_ws *ws = (gelu_ws *)0;
   int cnt;

   for(i=0;i < N;i += GELU_MAX_BATCH) {
      cnt = N-i;
      if(cnt > GELU_MAX_BATCH)
         cnt = GELU_MAX_BATCH;
      >DTYPE(INT16)SCRATCH((uint32_t)ws->x)[0:2*cnt-1] <= DTYPE(INT16) MEM((uint32_t)x,2*N)[2*i:2*(i+cnt)-1];      

      >FPU.V.MAC.ABS(N=cnt,y=(float *)ws->u,x1=(float *)ws->x); //u=fabs(x)

      >FPU.V.MAC(N=cnt,y=(float *)ws->a,A=1.0,x1=(float *)ws->u,x2=(float *)ws->u,C=0.044715); // a = 1.0f + 0.044715f * u * u

      >FPU.V.MAC(N=cnt,y=(float *)ws->a,x1=(float *)ws->a,x2=(float *)ws->u,C=-1.5957691216); // a = -1.5957691216f * u * a

      exponent(cnt,ws->a,ws->e,ws->tmp1,ws->tmp2,ws->tmp3,0.0,2); //e=expf(a)

      >FPU.V.MAC(N=cnt,y=(float *)ws->e1,A=1.0,x1=(float *)ws->e); //e1=e+1

      reciprocal(cnt,ws->e1,FPU_SET_W_FP32|FPU_SET_M_ADDR,ws->r,ws->tmp1); //r=1/e1

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.0,x1=(float *)ws->u,x2=(float *)ws->e,C=-1.0); //y=-u*e

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=0.0,x1=(float *)ws->y,x2=(float *)ws->r); //y=y*r

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=(float *)ws->y,x1=(float *)ws->u,C=0.5); //y=y+u*0.5

      >FPU.V.MAC(N=cnt,y=(float *)ws->y,A=(float *)ws->y,x1=(float *)ws->x,C=0.5); //y=y+x*0.5 
   
      >BARRIER;

      >DTYPE(INT16) MEM((uint32_t)x,2*N)[2*i:2*(i+cnt)-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y)[0:2*cnt-1]; 

      >BARRIER;  
   }
   >BARRIER;
}

//--------------------------------------------------------------------------
// One selected token row: signed INT8 weights and one IEEE FP16 scale per
// GS_DEFAULT values, producing IEEE FP16 output (not BFLOAT16).
// The FPU accepts INT32 inputs, FP32 scalar C and FP32 output. Its scalar C
// and output paths do not convert IEEE FP16. Use integer-only host format
// conversion around the FPU multiplication, and wait before reading results.
//--------------------------------------------------------------------------

#define EMBEDDING_BATCH    1024

typedef struct
{
   int32_t x[EMBEDDING_BATCH];
   uint32_t scale[EMBEDDING_BATCH/GS_DEFAULT]; // FP32 bits
   uint32_t y[EMBEDDING_BATCH];               // FP32 bits
} embedding_ws;

// IEEE binary16 -> binary32 bits, including subnormals; no host FP math.
// --------------------------------------------------------------------------
// embedding_fp16_to_f32_bits
//
// CPU bit conversion: IEEE binary16 bits -> equivalent binary32 bits.
// For sign s, exponent e and fraction m of the input half:
//   e=1..30: value=(-1)^s * 2^(e-15) * (1+m/1024)
//   e=0: value=(-1)^s * m * 2^-24 (including signed zero).
// e=31 maps infinity/NaN encodings. Subnormals are normalized by integer shifts.
// Returns uint32_t FP32 bits, not a numeric integer conversion; no CPU FP math.
// --------------------------------------------------------------------------

static uint32_t embedding_fp16_to_f32_bits(float16_t value) {
   uint32_t h=(uint16_t)value;
   uint32_t sign=(h & 0x8000u)<<16;
   uint32_t exponent=(h>>10)&31u;
   uint32_t mantissa=h & 1023u;
   if(exponent==0) {
      if(mantissa==0)
         return sign;
      exponent=113;
      while((mantissa & 1024u)==0) {
         mantissa<<=1;
         exponent--;
      }
      return sign | (exponent<<23) | ((mantissa & 1023u)<<13);
   }
   return sign | (((exponent==31)?255u:exponent+112u)<<23) | (mantissa<<13);
}

// IEEE binary32 bits -> binary16, round-to-nearest/ties-to-even.
// Match the reference converter, including subnormals and mantissa carry.
// --------------------------------------------------------------------------
// embedding_f32_bits_to_fp16
//
// CPU bit conversion: FP32 bits -> IEEE FP16 encoding with nearest/ties-even
// rounding. Re-bias exponent by -127+15 and reduce the fraction from 23 to
// 10 bits, carrying into the exponent when rounding requires it.
// Small results are encoded as subnormals or signed zero; overflow becomes
// signed infinity, and NaNs become a quiet half NaN. Not a BF16 conversion.
// Input/output are bit containers; no CPU floating-point instructions needed.
// --------------------------------------------------------------------------

static float16_t embedding_f32_bits_to_fp16(uint32_t bits) {
   uint32_t sign=(bits>>16)&0x8000u;
   uint32_t exponent=(bits>>23)&0xffu;
   uint32_t mantissa=bits & 0x7fffffu;
   int half_exponent;
   uint32_t rounded,remainder,halfway;
   int shift;
   if(exponent==255u)
      return (float16_t)(sign | 0x7c00u | (mantissa?0x200u:0u));
   half_exponent=(int)exponent-127+15;
   if(half_exponent>=31)
      return (float16_t)(sign | 0x7c00u);
   if(half_exponent<=0) {
      if(half_exponent < -10)
         return (float16_t)sign;
      mantissa|=0x800000u;
      shift=14-half_exponent;
      rounded=mantissa>>shift;
      remainder=mantissa & ((1u<<shift)-1u);
      halfway=1u<<(shift-1);
      rounded+=(remainder > halfway || (remainder==halfway && (rounded & 1u)));
      return (float16_t)(sign | rounded);
   }
   rounded=((uint32_t)half_exponent<<10) | (mantissa>>13);
   remainder=mantissa & 0x1fffu;
   rounded+=(remainder > 0x1000u || (remainder==0x1000u && (rounded & 1u)));
   return (float16_t)(sign | rounded);
}

// --------------------------------------------------------------------------
// kernel_llm_token_embedding_exe
//
// Dequantize ONE selected token row, not a lookup by token ID.
// Input weight[N] is signed INT8; scales[N/GS] is IEEE FP16; output[N] is IEEE
// FP16. Require N>0, N%GS_DEFAULT==0 and GS==GS_DEFAULT (normally 32).
// For g=0..N/GS-1, j=0..GS-1:
//   output[g*GS+j]=FP16_RNE(float(weight[g*GS+j])*FP16_decode(scales[g])).
// The caller selects the weight/scale row. RNE means nearest, ties to even.
// This attached version sign-extends weights to INT32 and decodes scales on
// CPU, runs the multiplication on FPU with FP32 scale/output, then packs the
// result to IEEE FP16 on CPU. Signed zero is restored before packing.
// It uses static aligned DDR staging, waits with kernel_llm_done once per
// batch (up to 1024 values), and flushes the CPU-written output before return.
// Thus it is synchronous and uses shared staging; overlapping calls must be
// serialized. The FP16 bit helpers handle subnormals without requiring native
// FP16 FPU input decoding. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_token_embedding_exe(int reqId,int N,int GS,
                                    const int8_t *weight,
                                    const float16_t *scales,
                                    float16_t *output) {
   embedding_ws *ws=0;
   // Fixed DDR staging avoids heap allocation and a large stack frame.
   // Each batch completes before this buffer is reused or the call returns.
   static embedding_ws host __attribute__((aligned(16)));
   int i,j,cnt;
   uint32_t bits;
   assert(GS==GS_DEFAULT);
   assert(N > 0 && (N%GS_DEFAULT)==0 && weight && scales && output);
   assert((EMBEDDING_BATCH%GS_DEFAULT)==0);
   assert(sizeof(embedding_ws) <= SRAM_SIZE);
   (void)reqId;

   for(i=0;i < N;i+=cnt) {
      cnt=N-i;
      if(cnt > EMBEDDING_BATCH)
         cnt=EMBEDDING_BATCH;

      for(j=0;j < cnt;j++)
         host.x[j]=(int32_t)weight[i+j];
      for(j=0;j < cnt/GS;j++)
         host.scale[j]=embedding_fp16_to_f32_bits(scales[i/GS+j]);

      __asm__ volatile("" ::: "memory");
      FLUSH_DATA_CACHE();
      __asm__ volatile("" ::: "memory");

      >DTYPE(INT16)SCRATCH((uint32_t)ws->x,2*cnt)[:] <= DTYPE(INT16)MEM((uint32_t)host.x,2*cnt)[:];

      >DTYPE(INT16)SCRATCH((uint32_t)ws->scale,2*cnt/GS)[:] <= DTYPE(INT16)MEM((uint32_t)host.scale,2*cnt/GS)[:];

      >BARRIER;

      // R counts additional executions; strides are bytes per group.
      >FPU.V.MAC(N=GS,R=cnt/GS-1,y=(float *)ws->y:4*GS,A=0.0,x1=(int32 *)ws->x:4*GS,x2=1.0,C=(float *)ws->scale:4);

      >BARRIER;

      >DTYPE(INT16)MEM((uint32_t)host.y,2*cnt)[:] <= DTYPE(INT16)SCRATCH((uint32_t)ws->y,2*cnt)[:];

      >BARRIER;

      kernel_llm_done();
      __asm__ volatile("" ::: "memory");
      FLUSH_DATA_CACHE();
      __asm__ volatile("" ::: "memory");

      for(j=0;j < cnt;j++) {
         bits=host.y[j];
         // MAC's +0 may discard a zero product's sign; retain the reference
         // multiplication sign before encoding IEEE FP16.
         if((bits & 0x7fffffffu)==0)
            bits=(host.scale[j/GS] & 0x80000000u) ^ ((host.x[j]<0)?0x80000000u:0u);
         output[i+j]=embedding_f32_bits_to_fp16(bits);
      }
   }

   // Subsequent queued kernels can consume the CPU-written FP16 output.
   __asm__ volatile("" ::: "memory");
   FLUSH_DATA_CACHE();
   __asm__ volatile("" ::: "memory");
}

//--------------------------------------------------------------------------
// Find max per blocks first with acceleration
// Then find the maximum value of the results from all the blocks
// This is used by greedy sampling to find best result 
//--------------------------------------------------------------------------

#define MAX_BATCH (4096)
#define MAX_GROUP_SZ 64

typedef struct  {
   uint16_t    x[MAX_BATCH];
   uint16_t    y[MAX_BATCH/MAX_GROUP_SZ];
} find_max_ws;

// --------------------------------------------------------------------------
// find_max
//
// CPU helper: return the index of the largest decoded BF16 value in x[N].
// For finite inputs and N>0: return first argmax(i=0..N-1) BF16_decode(x[i]).
// Strict comparison keeps the earliest equal maximum. NaNs are not specially
// handled. For N==0 it returns its initialized index 0, not a valid selection.
// --------------------------------------------------------------------------

static int find_max(uint16_t *x,int N)
{
   float f;
   float max=0;
   int i,found=0; 
   
   for(i=0;i < N;i++,x++) {
      f = BF2F(*x);
      if(i==0) {
         max = f;
         found = i;
      }
      else if(max < f) {
         max = f;
         found = i;
      }
   }
   return found;
}

#define K_MAX 128

#define MAX_K_GROUP_SZ 64

#define MAX_K_BATCH (MAX_K_GROUP_SZ*32)

typedef struct  {
   uint16_t    x[2][MAX_K_BATCH];
   uint16_t    y[2][MAX_K_BATCH/MAX_K_GROUP_SZ];
} find_max_k_ws;

// --------------------------------------------------------------------------
// kernel_llm_find_k_max
//
// CPU/FPU top-K selection for BF16 probability-like x[_N].
// Intended ranking values are v[i]=BF16_encode(scale*BF16_decode(x[i])).
// Writes descending top[K] indices and topp[K] BF16 values; returns status 0.
// There is no softmax or normalization. It ranks the SCALED/rounded values.
// Require 1<=K<=128 (only upper limit asserted). Candidate slots start at zero
// and only strictly larger values enter: this is intended for positive scores,
// not general signed logits. Fewer than K positive candidates leave zero slots.
// Indices are stored internally in uint16_t, requiring indices below 65536.
// The first transfer always reads 2048 values; later work rounds to groups of
// 64. Caller/transfer padding must be valid and must not win the ranking.
// FPU scales and finds group maxima; CPU skips groups below the current Kth
// value, then insertion-sorts candidates. Double-buffered SRAM overlaps the
// next tile with CPU scanning. Waits and flushes before reading mapped SRAM.
// Static candidate storage makes overlapping calls unsupported.
// --------------------------------------------------------------------------

int kernel_llm_find_k_max(float16_t *x,uint32_t _N,int K, float scale,int *top,float16_t *topp) {
   uint32_t cnt,cnt2;
   int N;
   int toggle=0;
   uint32_t v;
   uint32_t t;
   static union {
      struct {
         uint16_t idx;
         float16_t f;
      } s;
      uint32_t dw;
   } max[K_MAX];
   bool last;
   find_max_k_ws *ws;
   volatile find_max_k_ws *ws2;
   
   assert(K <= K_MAX);

   ws=(find_max_k_ws *)0;
   
   ws2 = (find_max_k_ws *)0x40000000;

   for(int i=0;i < K;i++) {
      max[i].dw = 0;
   }

   N = ((_N+MAX_K_GROUP_SZ-1)/MAX_K_GROUP_SZ)*MAX_K_GROUP_SZ;

   // Fetch tokens from DDR to SCRATCH

   >DTYPE(INT16)SCRATCH((uint32_t)&ws->x[toggle][0],MAX_K_BATCH)[:] <= DTYPE(INT16)MEM((uint32_t)x,_N)[0:MAX_K_BATCH-1];

   >FPU.V.MAC(N=MAX_K_BATCH,y=(bfloat *)ws->x[toggle],c=(float)scale,x1=(bfloat *)ws->x[toggle])...;

   >FPU.V.MAX(N=MAX_K_BATCH,y=(bfloat *)ws->y[toggle],x=(bfloat *)ws->x[toggle],g=63);

   for (int i = 0; i < N; i+=MAX_K_BATCH) {
      cnt = N-i;
      cnt = MIN(cnt,MAX_K_BATCH);
      cnt = MAX(cnt,MAX_K_GROUP_SZ);
      last = ((i+cnt) >= N)?true:false;  

      kernel_llm_done();
      
      if(!last) {
         // Prefetch tokens and get FPGA to process for next batch of tokens
         //  while RISCV is busy processing 
         cnt2 = N-(i+MAX_K_BATCH);
         cnt2 = MIN(cnt2,MAX_K_BATCH);
         cnt2 = MAX(cnt2,MAX_K_GROUP_SZ);

         >DTYPE(INT16)SCRATCH((uint32_t)&ws->x[!toggle][0],cnt2)[:] <= DTYPE(INT16)MEM((uint32_t)x,_N)[i+MAX_K_BATCH:i+MAX_K_BATCH+cnt2-1];

         >FPU.V.MAC(N=cnt2,y=(bfloat *)ws->x[!toggle],c=(float)scale,x1=(bfloat *)ws->x[!toggle])...;

         >FPU.V.MAX(N=cnt2,y=(bfloat *)ws->y[!toggle],x=(bfloat *)ws->x[!toggle],g=63);
      }

      FLUSH_DATA_CACHE();

      for(int j=0;j < cnt;j+=MAX_K_GROUP_SZ) {
         if( BFCMP(ws2->y[toggle][j/MAX_K_GROUP_SZ],max[K-1].s.f) <= 0)
            continue;
         for(int k=0;k < MAX_K_GROUP_SZ;k++) {
            v = ws2->x[toggle][j+k];
            if (BFCMP(v,max[K-1].s.f) > 0) {
               max[K-1].s.f = v;
               max[K-1].s.idx = i+j+k;
               // Push the new entries down the max probability list in order
               // of probability value
               for(int kk=K-1;kk >= 1;kk--) {
                  if(BFCMP(max[kk].s.f,max[kk-1].s.f) <= 0)
                     break;
                  t = max[kk-1].dw;max[kk-1].dw=max[kk].dw;max[kk].dw=t;
               }
            }
         }
      }
      toggle = !toggle;
   }

   for(int i=0;i < K;i++) {
      top[i] = (int)max[i].s.idx;
      topp[i] = max[i].s.f;
   }
   return 0;
}

// --------------------------------------------------------------------------
// kernel_llm_find_max
//
// Greedy BF16 argmax over DDR x[N]; returns an element index, not its value.
// For finite valid data, intended result is first argmax(i=0..N-1) decode(x[i]).
// First reduce each <=4096-element chunk, select its maximum on CPU, then
// reduce the winning chunk in groups of 64 and scan the winning group on CPU.
// Strict host comparisons retain earlier equal maxima. N must be positive.
// Reads round up to four and then to groups of 64 (group count rounded to four);
// caller/transfer padding must be valid and cannot introduce a winning value.
// Waits for accelerator completion and flushes cache before CPU SRAM reads.
// No explicit NaN policy is implemented.
// --------------------------------------------------------------------------

int kernel_llm_find_max(float16_t *x,uint32_t N) {
   uint32_t i,cnt,cnt2;
   float max;
   int maxi=0;
   int group;
   int numGroup;
   find_max_ws *ws=(find_max_ws *)0;
   volatile find_max_ws *ws2 = (find_max_ws *)0x40000000;

   for(i=0;i < N;i+=MAX_BATCH) {
      cnt = N-i;
      cnt = ((cnt+3)/4)*4;
      if(cnt > MAX_BATCH)
         cnt = MAX_BATCH;

      > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[i:i+cnt-1];

      >FPU.V.MAX(N=cnt,y=(bfloat *)ws->y,x=(bfloat *)ws->x);

      kernel_llm_done();

      FLUSH_DATA_CACHE();

      if(i==0) {
         maxi = i;
         max = BF2F(ws2->y[0]);
      }
      else {
         if(max < BF2F(ws2->y[0])) {
            maxi = i;
            max = BF2F(ws2->y[0]);
         }
      }
   } 

   cnt = N-maxi;

   cnt = ((cnt+MAX_GROUP_SZ-1)/MAX_GROUP_SZ)*MAX_GROUP_SZ;

   numGroup = cnt/MAX_GROUP_SZ;

   numGroup = ((numGroup+3)/4)*4;

   cnt = numGroup * MAX_GROUP_SZ;

   if(cnt > MAX_BATCH)
      cnt = MAX_BATCH;

   > DTYPE(INT16)SCRATCH((uint32_t)&ws->x[0],cnt)[:] <= DTYPE(INT16)MEM((uint32_t)x,N)[maxi:maxi+cnt-1];

   cnt2=(MAX_GROUP_SZ-1);

   >FPU.V.MAX(N=cnt,y=(bfloat *)ws->y,x=(bfloat *)ws->x,g=(FPU_SET_M_VALUE|FPU_SET_W_FP32)cnt2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   group = find_max((uint16_t *)(&ws2->y[0]),cnt/MAX_GROUP_SZ);

   return maxi+group*MAX_GROUP_SZ+find_max((uint16_t *)(&ws2->x[group*MAX_GROUP_SZ]),MAX_GROUP_SZ); 
}

// --------------------------------------------------------------------------
// kernel_llm_done
//
// Host completion fence: enqueue a completion marker on queue MAX_JOB_QUEUE-1
// and busy-wait until that queue reports done. No numerical operation.
// Use before CPU consumption/reuse of queued kernel buffers. This function
// alone does not flush the CPU data cache; callers handle cache coherence.
// --------------------------------------------------------------------------

void kernel_llm_done()
{
   ztaJobDone(ztaGetNextJobId(MAX_JOB_QUEUE-1)); 
   while(!ztaIsJobQueueDone(MAX_JOB_QUEUE-1));
}

//--------------------------------------------------------------------------
// Some tools to measure elapsed time between tick and tock.
//--------------------------------------------------------------------------

static uint32_t mytick;

// --------------------------------------------------------------------------
// kernel_tick
//
// Timing helper: wait for outstanding accelerator work, then save Time2Get()
// in the static mytick variable. No numerical tensor operation. A subsequent
// kernel_tock measures elapsed timer ticks including its completion wait.
// The one shared timestamp does not support nested independent measurements.
// --------------------------------------------------------------------------

void kernel_tick()
{
   ztaJobDone(ztaGetNextJobId(MAX_JOB_QUEUE-1)); 
   while(!ztaIsJobQueueDone(MAX_JOB_QUEUE-1));
   mytick = Time2Get();
}

// --------------------------------------------------------------------------
// kernel_tock
//
// Wait for accelerator completion and return
//   ((int)Time2Get()-(int)mytick)/120,
// using integer division and the existing signed casts. This is timer ticks
// scaled by 120; interpreting it as microseconds requires a 120 MHz timer.
// No clock calibration or explicit counter-wrap handling is performed here.
// --------------------------------------------------------------------------

uint32_t kernel_tock()
{
   ztaJobDone(ztaGetNextJobId(MAX_JOB_QUEUE-1)); 
   while(!ztaIsJobQueueDone(MAX_JOB_QUEUE-1));
   return (((int)Time2Get()-(int)mytick))/120;
}
