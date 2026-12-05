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
#include "vlm.p.img"

// --------------------------------------------------------------------------
// VLM kernel conventions and notation
//
// This file schedules DDR/SCRATCH transfers, PCORE integer dot products and
// FPU scaling. vlm.p supplies the matching integer workers. The five public
// entry points are projection, INT16 linear (strided and contiguous), INT8
// weight linear, and strided quantize/reorder. reciprocal and the two linear
// workers are internal helpers.
//
// For a linear layer: T=tokens, N=input width, D=output width, GS=group size,
// G=N/GS. Indices are t=0..T-1, o=0..D-1, g=0..G-1, j=0..GS-1.
// qx[t,n] and qw[o,n] mean logical integer values BEFORE weight reordering.
// SX[t,g] and SW[g,o] mean decoded floating-point scale values.
// SUM(j=0..GS-1) means sum over every integer j from 0 through GS-1.
//
// Format contracts (float16_t is only a 16-bit storage type):
//   Projection: signed INT8 pixels, INT16 weights, FP32 scales/position/output.
//   INT16 linear: INT16 activations/weights; BF16 x_s AND BF16 w_s; FP32 output.
//   Q8 linear: INT16 activations, INT8 weights; BF16 x_s, IEEE FP16 w_s;
//              FP32 bias/output. Q8 describes weights, not activations.
//   Quantize/reorder: FP32 input -> INT16 values and BF16 scales.
//
// PCORE accumulates integer products and exports signed INT32 bit patterns.
// PACK32 joins ACC_LO/ACC_HI; it does not convert integers to floating point.
// Even when a SCRATCH member is declared float, x1=(int32 *) asks the FPU to
// convert those stored INT32 bits. Subsequent scaled sums/results are FP32.
// The formulas express the logical operation; finite precision, accumulator
// range and the supplied scale encodings determine numerical differences.
//
// Public strides count elements of the referenced array, not bytes. In FPU
// commands, ':step' is a byte address increment between repeated operations.
// DTYPE(INT16) also transports raw halves of FP32/INT32 words; such a transfer
// does not imply numerical conversion to INT16.
//
// BARRIER orders accelerator work; it is not the host completion wait.
// The caller follows the normal cache protocol and waits with kernel_llm_done()
// before CPU consumption/reuse of buffers. Buffers must remain alive until
// completion. The request-ID arguments are retained for interface compatibility;
// these functions do not use them to signal completion.
// --------------------------------------------------------------------------

// Every kernel module must be declared with line below

>DECLARE_MODULE; 

#define MATMUL_BATCH (VECTOR_WIDTH*NUM_THREAD_PER_CORE) 

// --------------------------------------------------------------------------
// REQUEST: descriptors passed synchronously to a dual-hart linear worker.
// All address fields refer to caller-owned DDR buffers. N/D/GS/tokens and scale
// have the meanings above. bias==0 selects zero bias. input_stride and
// output_stride are used only by the INT16 worker; Q8 uses contiguous rows.
// The public wrapper initializes this stack descriptor before dispatch.
// --------------------------------------------------------------------------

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
// reciprocal -- internal, elementwise reciprocal refinement in SCRATCH.
// Inputs: cnt values at x, decoded using xfmt (format plus address-mode flags).
// Outputs: y[0..cnt-1] in FP32. temp[0..cnt-1] is overwritten with FP32 scratch.
// In the quantizer, x contains BF16 scale bits despite the float* signature.
// Keep x, y and temp separate while these dependent operations execute.
//
// For each element i=0..cnt-1, let u[i]=decode_xfmt(x[i]):
//   r0[i] = FPU_RECIPROCAL(u[i])
//   rk+1[i] = rk[i] * (2 - u[i]*rk[i]), k=0,1,2
//   y[i] = r3[i] ~= 1/u[i].
// Each iteration forms temp=2-u*r, then r=temp*r. This is three Newton-Raphson
// steps after the hardware estimate. cnt==1 selects scalar instructions;
// otherwise the same equations run in vector mode. This helper adds no zero,
// NaN or infinity branch; special-value behavior comes from the FPU.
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
// Patch projection geometry (used by kernel_llm_projection_exe below).
// PATCH_DIM=16, PATCHSZ=256, OSZ=768. One patch is 16x16 RGB pixels, flattened
// channel first: all 256 red values, then green, then blue; each plane is
// row-major. Patches themselves are enumerated left-to-right, then top-to-bottom.
// The PCORE workers accumulate a complete 768-element integer dot product.
// The FPU applies an output-specific FP32 scale and adds the FP32 position term.
// --------------------------------------------------------------------------

// This VLM projector works with parameter below.

#define PATCH_DIM (16) // Patch dimension (16x16)

#define PATCHSZ   (256) // PATCH_DIM*PATCH_DIM

#define OSZ       (768) // Size for each output vectors.

#define OBATCH    (3*NUM_THREAD_PER_CORE) // Number of output elements per patches to processed at one interation

#define PBATCH    32 // Max number of pbatch that we can support

typedef struct {
   uint16_t o[PBATCH][OBATCH][2];  
   float y[PBATCH][OBATCH];
   float y2[PBATCH][OBATCH];
   float dummy[OBATCH];
   float scale[OBATCH];
} projection_ws; 

// --------------------------------------------------------------------------
// kernel_llm_projection_exe -- image patches -> FP32 vision-token embeddings.
// Inputs:
//   img: signed INT8 [3][H][W], planar R/G/B; expected values -127..127.
//   weight: INT16 [768][3][16][16], ordinary row-major, not linear-kernel packing.
//   weight_scale: FP32 [768], one scale per output channel.
//   position: FP32 [P][768], with any projection bias already folded in.
//   W=imageWidth, H=imageHeight; this implementation asserts W==H and W=256/512.
// Output: output, FP32 [P][768], P=(H/16)*(W/16): 256 or 1024 tokens.
// reqId is unused. All input/output arrays reside in DDR.
//
// Let C=W/16, pr=t/C (integer division), pc=t%C. For t=0..P-1,
// o=0..767, c=0..2, r=0..15, u=0..15:
//   patch[t,c,r,u] = img[c,16*pr+r,16*pc+u]
//   dot[t,o] = SUM(c=0..2) SUM(r=0..15) SUM(u=0..15)
//                  patch[t,c,r,u] * weight[o,c,r,u]
//   output[t,o] = position[t,o] + weight_scale[o] * dot[t,o].
// The function does not normalize pixels or add a separate bias. Input
// normalization (such as division by 127) belongs in weight_scale; a bias term
// belongs in position before this call. Dot products must fit the integer path.
//
// Execution: select a patch batch that fits the image and PBATCH; process OBATCH
// output channels at a time. start clears accumulators, start2 rewinds each
// color plane, exe consumes one 16-pixel row, and done exports low/high halves.
// Vector lanes represent patches; threads each compute three output channels.
// The FPU converts the assembled INT32 dot products, scales, adds position and
// writes FP32 outputs. Final BARRIER queues ordering, not a CPU completion wait.
// --------------------------------------------------------------------------

void kernel_llm_projection_exe(
   int reqId,
   int8_t *img,
   float *output,
   int16_t *weight,
   float *weight_scale,
   float *position,
   int imageWidth,
   int imageHeight)
{
   int xsz,ysz,patch;
   int o,x,y,z;
   int color;
   int ocnt;
   int npcore;
   int pbatch,grid_dx,grid_dy;
   int npatch;
   projection_ws *ws;

   assert(imageWidth==imageHeight && (imageWidth==256 || imageWidth==512));
   npatch=(imageWidth/PATCH_DIM)*(imageHeight/PATCH_DIM);
   ztaInitPcore(zta_pcore_img);

   ws = (projection_ws *)0;
   
   // Find out how to map images to pcore 
   // Also depends on SCRATCH memory space available

   npcore=NUM_PCORE;
   for(;;) {
      if(npcore==2) {
         grid_dx=2;
         grid_dy=1;
         pbatch=grid_dx*grid_dy*VECTOR_WIDTH;
      } else if(npcore==4) {
         grid_dx = 4;   
         grid_dy = 1;
         pbatch=grid_dx*grid_dy*VECTOR_WIDTH;
      } else if(npcore==8) {
         grid_dx = 4;   
         grid_dy = 2;
         pbatch=grid_dx*grid_dy*VECTOR_WIDTH;
      } else {
         assert(0);
      }
      // A patch batch must fit the image as well as on-chip scratch. At 256
      // pixels use two cores (16 patches) instead of fetching a 512-pixel row.
      xsz=grid_dx*VECTOR_WIDTH*PATCH_DIM;
      ysz=grid_dy*PATCH_DIM;
      if(pbatch <= PBATCH && xsz <= imageWidth && ysz <= imageHeight &&
         imageWidth%xsz==0 && imageHeight%ysz==0)
         break;
      npcore = npcore/2;
   }

   // Number of patches to process in one interation
   pbatch=grid_dx*grid_dy*VECTOR_WIDTH;

   // How much pixels to fectch in X direction per interation
   xsz = (grid_dx*VECTOR_WIDTH)*PATCH_DIM;

   // How much pixes to fetch in Y direction per interation
   ysz = PATCH_DIM*grid_dy;

   // OBATCH is divided among threads, ocnt is number of OBATCH elements per thread
   ocnt = OBATCH/NUM_THREAD_PER_CORE;
  
   // This tensor to map image patches to pcore memory space

   >$IMAGE := 
   >SCATTER DTYPE(INT16)
   >FOR(K=0:PATCH_DIM-1)
   >  FOR(I=0:VECTOR_WIDTH-1)
   >     FOR(M=0:grid_dy-1)
   >        FOR(J=0:grid_dx-1) 
   >           FOR(L=0:PATCH_DIM/2-1)
   >              PCORE(grid_dy,grid_dx)[M][J].llm_vision_encoder::x(PATCH_DIM,PATCH_DIM/2,VECTOR_WIDTH)[K][L][I];

   patch=0;
   for(y=0,patch=0;y < imageHeight;y += ysz) { // Going down the column, 1 patch at a time
      for(x=0;x < imageWidth;x += xsz) { // Each time, download all the patches for the row
         for(o=0;o < OSZ;o+=OBATCH) { // For each patch, process NUM_THREAD_PER_CORE output elements at a time
            >EXE_LOCKSTEP(llm_vision_encoder::start,npcore);
            for(color=0;color < 3;color++) { 
               // Download the image patches
               > $IMAGE <= DTYPE(INT16) MEM((uint32_t)img,3,imageHeight,imageWidth/2)[color][y:y+ysz-1][x/2:(x+xsz)/2-1];
               >EXE_LOCKSTEP(llm_vision_encoder::start2,npcore);
               // Then download the weight and then compute
               // There are OSZ computes to do per patch. Do it in batches of OBATCH 
               for(z=0;z < PATCH_DIM;z++) {
                  >DTYPE(INT16) FOR(I=0:ocnt-1) PCORE(npcore)[*].THREAD[:].llm_vision_encoder::w(ocnt,2,VECTOR_WIDTH)[I][:][:] <= 
                  >DTYPE(INT16)MEM((uint32_t)weight,OSZ,3,PATCH_DIM,PATCH_DIM)[o:o+OBATCH-1][color][z][:]; 
                  >EXE_LOCKSTEP(llm_vision_encoder::exe,npcore);
               }
            }
            >EXE_LOCKSTEP(llm_vision_encoder::done,npcore);

            // Retrieve results and send to SRAM for scaling processing
            // The results is INT32. Since pcores are 16-bit, we retrieve the low and high values of the INT32
            
            >DTYPE(INT16) SCRATCH((uint32_t)ws->o,pbatch,OBATCH,2)[:][:][0] <=
            >FOR(I=0:VECTOR_WIDTH-1) 
            >  FOR(M=0:grid_dy-1)
            >  FOR(J=0:grid_dx-1)
            >     FOR(L=0:ocnt-1)
            >        FOR(K=0:NUM_THREAD_PER_CORE-1)
            >           DTYPE(INT16) PCORE(grid_dy,grid_dx)[M][J].THREAD[K].llm_vision_encoder::w[L][I];

            >DTYPE(INT16) SCRATCH((uint32_t)ws->o,pbatch,OBATCH,2)[:][:][1] <=
            >FOR(I=0:VECTOR_WIDTH-1) 
            >  FOR(M=0:grid_dy-1)
            >  FOR(J=0:grid_dx-1)
            >     FOR(L=ocnt:2*ocnt-1)
            >        FOR(K=0:NUM_THREAD_PER_CORE-1) 
            >           DTYPE(INT16) PCORE(grid_dy,grid_dx)[M][J].THREAD[K].llm_vision_encoder::w[L][I];

            // Download the scale for this OBATCH
            >DTYPE(INT16) SCRATCH((uint32_t)ws->scale,2*OBATCH)[:] <= DTYPE(INT16) MEM((uint32_t)weight_scale,2*OSZ)[2*o:2*(o+OBATCH)-1];
            
            // Download the position for this OBATCH
            >DTYPE(INT16) SCRATCH((uint32_t)ws->y,pbatch,2*OBATCH)[:][:] <= 
            >DTYPE(INT16) MEM((uint32_t)position,npatch,OSZ*2)[patch:patch+pbatch-1][2*o:2*(o+OBATCH)-1];

            // Apply the FP32 weight scale and the position term (bias already folded).
            // Feed it though FPU for floating point arithmetic
            >FPU.V.MAC(N=OBATCH,R=pbatch,y=(float *)ws->y2:OBATCH*4,A=(float *)ws->y:OBATCH*4,x1=(int32 *)ws->o:OBATCH*4,x2=(float *)ws->scale);  
               
            // Send final results to DDR...
            >DTYPE(INT16) MEM((uint32_t)output,npatch,2*OSZ)[patch:patch+pbatch-1][2*o:2*(o+OBATCH)-1] <=
            >DTYPE(INT16) SCRATCH((uint32_t)ws->y2,pbatch,2*OBATCH)[:][:]; 
         }
         patch += pbatch;
      }
   }
   >BARRIER; 
}


// --------------------------------------------------------------------------
// INT16 linear storage shared by generic, Q*K^T and P*V execution paths.
// s4[token][output] holds the running FP32 sum. s3 holds packed INT32 group
// dots before FPU conversion, then temporary FP32 bias/scale results. s2 holds
// BF16 activation scales; s1 holds BF16 weight scales; bias holds FP32 values.
// Two group slots are reserved for the Q*K^T mapping. Each hart uses its own
// half of SCRATCH. Sizes depend on llm_p.h; with LINEAR_BATCH=8 and
// MATMUL_BATCH=128 this workspace occupies 13,344 bytes.
// --------------------------------------------------------------------------

typedef struct
{
   float       bias[MATMUL_BATCH];
   float       s4[LINEAR_BATCH][MATMUL_BATCH];
   float       s3[LINEAR_BATCH*2*MATMUL_BATCH];
   float16_t   s2[LINEAR_BATCH*2];
   float16_t   s1[2*MATMUL_BATCH];
} linear_i16_ws;

// --------------------------------------------------------------------------
// linear_i16_work -- internal dual-hart worker for both INT16 linear APIs.
// _p points to REQUEST; pid=0/1 selects the hart and its SCRATCH half.
// For each assigned t,o, compute one signed INT32 dot per quantization group:
//   dot[t,o,g] = SUM(j=0..GS-1) qx[t,g*GS+j] * qw[o,g*GS+j]
//   A[t,o] = SUM(g=0..G-1) SX[t,g] * SW[g,o] * dot[t,o,g]
//   result[t*output_stride+o] = scale * (A[t,o] + bias[o]).
// SX and SW are BF16 decoded to FP32; missing bias means zero. Group products
// are accumulated in increasing g order, including the two-group path.
//
// Generic mapping: core c owns local tokens c, c+4, ...; all cores reuse the
// same weight tile. matmul consumes 8 input elements per call (GS/8 calls/group).
// Q*K^T mapping is selected exactly when N=64, GS=32, D>=4*MATMUL_BATCH and
// D%(2*MATMUL_BATCH)==0. Core 2*k+h handles group h=0/1 and tokens k,k+2,...
// for k=0/1; matmul_qk gives each core more local token accumulators.
// This is a scheduling specialization: it does not itself transpose or softmax.
//
// Harts normally split output tiles. If D=64, GS=32 and tokens>LINEAR_BATCH,
// they instead split complete token batches (the P*V-oriented mapping).
// Short final batches export only real tokens. PACK32 assembles each dot in s3;
// x1=(int32 *) converts it before scale multiplication. ztaTaskYield permits
// cooperative scheduling; it is not the caller's completion wait.
// --------------------------------------------------------------------------

static void linear_i16_work(void *_p,int pid)
{
   REQUEST *req=(REQUEST *)_p;
   linear_i16_ws *ws;
   int token,batchsz,full,tail,cores,y,ystart,ymax,split,cnt,nth;
   int g,gs,groups,factor,group_batch,tokens_per_round,z,k,t,nc,ii,s,e;
   int token_start=0,token_end,token_split;
   uint32_t x_v,x_s,result,result2,a_type,a;
   float16_t *s1,*s2;
   float *s3,*out;
   bool qk,split_tokens;

   assert(NUM_PCORE==4 && VECTOR_WIDTH==8 && LLM_GS==8);
   assert(LINEAR_BATCH > 0 && LINEAR_BATCH%NUM_PCORE==0);
   assert(2*LINEAR_I16_QK_PCORE_BATCH <= LLM_GS);
   assert(sizeof(linear_i16_ws) <= SRAM_SIZE/2);
   assert(req->tokens >= 0 && req->N > 0 && req->D > 0 && req->GS > 0);
   assert(req->N%req->GS==0 && req->GS%LLM_GS==0);
   assert(req->D%VECTOR_WIDTH==0);
   assert(req->input_stride >= req->N && req->input_stride%req->GS==0);
   assert(req->output_stride >= req->D);
   ws=(linear_i16_ws *)((pid==0)?0:(SRAM_SIZE/2));

   qk=(req->N==64 && req->GS==32 && req->D>=4*MATMUL_BATCH &&
       req->D%(2*MATMUL_BATCH)==0);
   split_tokens=(req->D==64 && req->GS==32 && req->tokens>LINEAR_BATCH);
   groups=req->N/req->GS;
   factor=req->GS/LLM_GS;
   group_batch=qk?2:1;
   tokens_per_round=NUM_PCORE/group_batch;
   split=((req->D/2+MATMUL_BATCH-1)/MATMUL_BATCH)*MATMUL_BATCH;
   if(split > req->D)
      split=req->D;
   ystart=(pid==0)?0:split;
   ymax=(pid==0)?split:req->D;
   token_end=req->tokens;
   if(split_tokens) {
      // Give each hart complete reuse batches to avoid extra weight reads.
      token_split=(((req->tokens+LINEAR_BATCH-1)/LINEAR_BATCH+1)/2)*LINEAR_BATCH;
      if(token_split > req->tokens)
         token_split=req->tokens;
      token_start=(pid==0)?0:token_split;
      token_end=(pid==0)?token_split:req->tokens;
      ystart=0;
      ymax=req->D;
   }

   for(token=token_start,x_v=req->x_v+token_start*req->input_stride*2,
       x_s=req->x_s+token_start*(req->input_stride/req->GS)*2,
       result=req->result+token_start*req->output_stride*4;
       token < token_end;
       token+=LINEAR_BATCH,x_v+=LINEAR_BATCH*req->input_stride*2,
       x_s+=LINEAR_BATCH*(req->input_stride/req->GS)*2,
       result+=LINEAR_BATCH*req->output_stride*4)
   {
      batchsz=token_end-token;
      if(batchsz > LINEAR_BATCH)
         batchsz=LINEAR_BATCH;
      full=batchsz/tokens_per_round;
      tail=batchsz%tokens_per_round;
      cores=((batchsz < tokens_per_round)?batchsz:tokens_per_round)*group_batch;

      for(y=ystart;y < ymax;y+=MATMUL_BATCH)
      {
         cnt=ymax-y;
         if(cnt > MATMUL_BATCH)
            cnt=MATMUL_BATCH;
         nth=cnt/VECTOR_WIDTH;
         s=y*LLM_GS;
         e=(y+cnt)*LLM_GS;

         if(req->bias) {
            >DTYPE(INT16)SCRATCH((uint32_t)ws->bias,2*MATMUL_BATCH)[0:2*cnt-1] <= DTYPE(INT16)MEM(req->bias,2*req->D)[2*y:2*(y+cnt)-1];
         }

         for(g=0;g < groups;g+=group_batch)
         {
            if(qk) {
               >EXE_LOCKSTEP(linear_i16::matmul_qk_begin,cores);
            } else {
               >EXE_LOCKSTEP(linear_i16::matmul_begin,cores);
            }
            ztaTaskYield();

            for(gs=0;gs < factor;gs++)
            {
               if(qk) {
                  >DTYPE(INT16)PCORE(2,2)[*][0:1].THREAD[0:nth-1].linear_i16::w[0:LLM_GS-1][:] <= DTYPE(INT16)MEM(req->w_v,factor,groups,req->D*LLM_GS)[gs][g:g+1][s:e-1];

                  if(full > 0) {
                     >FOR(L=0:full-1)
                     >  FOR(K=0:1)
                     >     FOR(J=0:1)
                     >        FOR(I=0:VECTOR_WIDTH-1)
                     >           DTYPE(INT16)PCORE(2,2)[K][J].linear_i16::x[L][I] <=
                     >           DTYPE(INT16)MEM(x_v,batchsz,req->input_stride/req->GS,req->GS)[0:full*2-1][g:g+1][gs*LLM_GS:(gs+1)*LLM_GS-1];
                  }
                  if(tail > 0) {
                     >DTYPE(INT16)PCORE[0:1].linear_i16::x[full][:] <= DTYPE(INT16)MEM(x_v,batchsz,req->input_stride/req->GS,req->GS)[full*2][g:g+1][gs*LLM_GS:(gs+1)*LLM_GS-1];
                  }
                  >EXE_LOCKSTEP(linear_i16::matmul_qk,cores);
                  if(gs==factor-1) {
                     >EXE_LOCKSTEP(linear_i16::matmul_qk_end,cores);
                  }
               } else {
                  >DTYPE(INT16)PCORE[*].THREAD[0:nth-1].linear_i16::w[0:LLM_GS-1][:] <= DTYPE(INT16)MEM(req->w_v,factor,groups,req->D*LLM_GS)[gs][g][s:e-1];

                  if(full > 0) {
                     >FOR(L=0:full-1)
                     >  FOR(K=0:NUM_PCORE-1)
                     >     FOR(I=0:VECTOR_WIDTH-1)
                     >        DTYPE(INT16)PCORE[K].linear_i16::x[L][I] <=
                     >        DTYPE(INT16)MEM(x_v,batchsz,req->input_stride/req->GS,req->GS)[0:full*NUM_PCORE-1][g][gs*LLM_GS:(gs+1)*LLM_GS-1];
                  }
                  if(tail > 0) {
                     >DTYPE(INT16)PCORE[0:tail-1].linear_i16::x[full][:] <= DTYPE(INT16)MEM(x_v,batchsz,req->input_stride/req->GS,req->GS)[full*NUM_PCORE:batchsz-1][g][gs*LLM_GS:(gs+1)*LLM_GS-1];
                  }
                  >EXE_LOCKSTEP(linear_i16::matmul,cores);
                  if(gs==factor-1) {
                     >EXE_LOCKSTEP(linear_i16::matmul_end,cores);
                  }
               }
               ztaTaskYield();
            }

            // Pack [token][group][output] and export only real tokens.
            for(k=0,t=0;t < batchsz;k++,t+=tokens_per_round)
            {
               nc=batchsz-t;
               if(nc > tokens_per_round)
                  nc=tokens_per_round;
               if(qk) {
                  >DTYPE(INT16)SCRATCH((uint32_t)ws->s3,LINEAR_BATCH,group_batch,MATMUL_BATCH,2)[t:t+nc-1][:][0:cnt-1][:] <=
                  >PACK32 DTYPE(INT16)PCORE(2,2)[0:nc-1][0:1].THREAD[0:nth-1].linear_i16::w(LINEAR_I16_QK_PCORE_BATCH,2,VECTOR_WIDTH)[k][:][:];
               } else {
                  >DTYPE(INT16)SCRATCH((uint32_t)ws->s3,LINEAR_BATCH,group_batch,MATMUL_BATCH,2)[t:t+nc-1][:][0:cnt-1][:] <=
                  >PACK32 DTYPE(INT16)PCORE[0:nc-1].THREAD[0:nth-1].linear_i16::w(LINEAR_I16_PCORE_BATCH,2,VECTOR_WIDTH)[k][:][:];
               }
            }

            >DTYPE(INT16)SCRATCH((uint32_t)ws->s1,2,MATMUL_BATCH)[0:group_batch-1][0:cnt-1] <= DTYPE(INT16)MEM(req->w_s,groups,req->D)[g:g+group_batch-1][y:y+cnt-1];
            >DTYPE(INT16)SCRATCH((uint32_t)ws->s2,LINEAR_BATCH,group_batch)[0:batchsz-1][:] <= DTYPE(INT16)MEM(x_s,batchsz,req->input_stride/req->GS)[:][g:g+group_batch-1];

            for(z=0;z < batchsz;z++) {
               for(ii=0;ii < group_batch;ii++) {
                  s1=&ws->s1[ii*MATMUL_BATCH];
                  s2=&ws->s2[z*group_batch+ii];
                  s3=&ws->s3[(z*group_batch+ii)*MATMUL_BATCH];
                  // Accumulate groups in the same FP32 order in both mappings.
                  a_type=((g==0 && ii==0)?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;
                  a=(uint32_t)((g==0 && ii==0)?0:ws->s4[z]);
                  if(z==batchsz-1 && ii==group_batch-1) {
                     >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],A=(a_type)a,c=(bfloat *)s2,x2=(bfloat *)s1,x1=(int32 *)s3);
                  } else {
                     >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],A=(a_type)a,c=(bfloat *)s2,x2=(bfloat *)s1,x1=(int32 *)s3)...;
                  }
               }
            }
            ztaTaskYield();
         }

         for(z=0,result2=result;z < batchsz;z++,result2+=req->output_stride*4)
         {
            out=ws->s4[z];
            s3=&ws->s3[z*group_batch*MATMUL_BATCH];
            if(req->bias) {
               >FPU.V.MAC(N=cnt,y=(float *)s3,A=(float *)ws->bias,x1=(float *)ws->s4[z]);
               if(req->scale != 1.0f) {
                  >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],x1=(float *)s3,c=(float)req->scale);
               } else {
                  out=s3;
               }
            } else if(req->scale != 1.0f) {
               >FPU.V.MAC(N=cnt,y=(float *)s3,x1=(float *)ws->s4[z],c=(float)req->scale);
               out=s3;
            }
            >DTYPE(INT16)MEM(result2,2*req->D)[2*y:2*(y+cnt)-1]
            > <= DTYPE(INT16)SCRATCH((uint32_t)out,2*MATMUL_BATCH)[0:2*cnt-1];
         }
      }
   }
}


// --------------------------------------------------------------------------
// kernel_llm_linear_i16_strided_exe -- grouped INT16 linear/attention operation.
// T=tokens, G=N/GS. All arrays are DDR buffers; scales are stored as 16-bit bits.
//   x_v: INT16 rows, qx[t,n]=x_v[t*input_stride+n], n=0..N-1.
//   x_s: BF16 rows, SX[t,g]=decode_BF16(x_s[t*(input_stride/GS)+g]).
//   w_v: reordered INT16 logical matrix qw[D][N]; see packing below.
//   w_s: BF16 [G][D], SW[g,o]=decode_BF16(w_s[g*D+o]).
//   bias: optional FP32 [D], or NULL for zero bias.
//   result: FP32 rows, result[t*output_stride+o], o=0..D-1.
//   scale: FP32 multiplier applied AFTER adding bias; it multiplies bias too.
//   _req_id: unused compatibility parameter.
//
// Math, with all summation bounds explicit:
//   result[t*output_stride+o] = scale * (bias[o] +
//     SUM(g=0..G-1) SX[t,g]*SW[g,o] *
//       SUM(j=0..GS-1) qx[t,g*GS+j]*qw[o,g*GS+j]).
// Equivalently use Xhat[t,n]=SX[t,n/GS]*qx[t,n] and
// What[o,n]=SW[n/GS,o]*qw[o,n]: Y=scale*(Xhat*What^T+bias).
// The grouped execution uses INT32 dots followed by FP32 operations.
//
// Weight packing, V=VECTOR_WIDTH=8, L=LLM_GS=8, F=GS/L:
//   physical w_v shape [F][G][D/V][L][V] of INT16;
//   qw[o,n] is at [ (n%GS)/L ][ n/GS ][ o/V ][ n%L ][ o%V ].
// Divisions in these indices are integer divisions. A conventional [D][N]
// weight array must be reordered before calling. w_s is group-major [G][D].
//
// Requirements checked by the worker: four PCOREs, V=L=8; T>=0; N,D,GS>0;
// N%GS==0, GS%8==0, D%8==0; input_stride>=N and input_stride%GS==0;
// output_stride>=D; configured batches/workspace must fit local storage.
// Only the first N input / D output elements of each strided row are used.
// For Q*K^T use logical X=Q, W=K, usually scale=1/sqrt(head_width), bias=NULL.
// For P*V use logical X=P, W=V^T, usually scale=1 and bias=NULL.
// The wrapper initializes the PCORE program, dispatches linear_i16_work on
// both harts, then queues a BARRIER. It adds no activation or softmax.
// --------------------------------------------------------------------------

void kernel_llm_linear_i16_strided_exe(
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
   int output_stride
) {
   REQUEST req; 

   ztaInitPcore(zta_pcore_img);

   req.N = N;
   req.D = D;
   req.GS = GS;
   req.tokens = tokens;
   req.x_v = (unsigned int)x_v;
   req.x_s = (unsigned int)x_s;
   req.w_v = (unsigned int)w_v;
   req.w_s = (unsigned int)w_s;
   req.result = (unsigned int)result;
   req.bias = (unsigned int)bias;
   req.scale = scale;
   req.input_stride = input_stride;
   req.output_stride = output_stride;

   ztaDualHartExecute(linear_i16_work,&req);

   >BARRIER; 
}

// --------------------------------------------------------------------------
// kernel_llm_linear_i16_exe -- contiguous-row wrapper for the strided INT16 API.
// Same parameters, scale encodings, reordered weights and grouped formula as
// kernel_llm_linear_i16_strided_exe, with input_stride=N and output_stride=D.
// Thus x_v is [T][N], x_s is BF16 [T][G], result is FP32 [T][D], and
//   result[t*D+o] = scale * (bias[o] +
//     SUM(g=0..G-1) SX[t,g]*SW[g,o] *
//       SUM(j=0..GS-1) qx[t,g*GS+j]*qw[o,g*GS+j]).
// This wrapper adds no arithmetic or copying; it delegates to the strided API.
// req_id is forwarded but unused by that API. NULL bias means zero.
// --------------------------------------------------------------------------

void kernel_llm_linear_i16_exe(
   int req_id,int tokens,int N,int D,int GS,
   int16_t *x_v,float16_t *x_s,int16_t *w_v,float16_t *w_s,
   float *result,float *bias,float scale)
{
   kernel_llm_linear_i16_strided_exe(req_id,tokens,N,D,GS,
                                    x_v,x_s,w_v,w_s,result,
                                    bias,scale,N,D);
}

// --------------------------------------------------------------------------
// Q8 linear workspace: one running FP32 s4 vector per local token, packed INT32
// s3 group dots reused for FP32 postprocessing, BF16 activation scales s2,
// IEEE FP16 weight scales s1, and optional FP32 bias. Each hart owns half of
// SCRATCH. Weight reuse across tokens is controlled by LINEAR_Q8_BATCH;
// with batch 8, each of four PCOREs handles two local tokens.
// --------------------------------------------------------------------------

typedef struct
{
   float       bias[MATMUL_BATCH];
   float       s4[LINEAR_Q8_BATCH][MATMUL_BATCH];
   float       s3[LINEAR_Q8_BATCH][MATMUL_BATCH];
   float16_t   s2[LINEAR_Q8_BATCH];
   float16_t   s1[MATMUL_BATCH];
} linear_q8_ws;

// --------------------------------------------------------------------------
// linear_q8 -- internal dual-hart worker for kernel_llm_linear_exe.
// _p points to REQUEST; pid=0/1 selects a disjoint output-tile range and a
// SCRATCH half. Activations/results use contiguous rows; this worker ignores
// the INT16-only stride fields.
//   dot[t,o,g] = SUM(j=0..GS-1) qx[t,g*GS+j]*qw[o,g*GS+j]
//   A[t,o] = SUM(g=0..G-1) decode_BF16(x_s[t*G+g]) *
//                         decode_FP16(w_s[g*D+o]) * dot[t,o,g]
//   result[t*D+o] = scale * (A[t,o] + bias[o]), with NULL bias meaning zero.
// qx is INT16, qw is signed INT8, dots are INT32, scaled accumulation is FP32.
//
// Each core c handles token slots c,c+4,... while weights are broadcast once
// per tile. Each PCORE matmul call consumes 16 inputs (two 8-value activation
// vectors and eight packed pairs of weight bytes); there are GS/16 calls/group.
// PACK32 assembles each exported dot in s3. FPU x1 converts INT32, scalar c
// decodes the BF16 activation scale, and vector x2 decodes IEEE FP16 weights.
// The first group initializes A=0; subsequent groups add to the previous sum.
// Bias is added after all groups, then the global scale is applied. Final
// partial token batches export only valid tokens, with no padded DDR rows.
// --------------------------------------------------------------------------

static void linear_q8(void *_p,int pid)
{
   REQUEST *req=(REQUEST *)_p;
   linear_q8_ws *ws;
   int token,batchsz,full,tail,cores,y,ystart,ymax,split,cnt,nth;
   int g,gs,groups,factor,z,k,t,nc,s,e;
   uint32_t x_v,x_s,result,result2,a_type,a;
   float *out;

   assert(NUM_PCORE==4 && VECTOR_WIDTH==8 && LLM_GS==8);
   assert(LINEAR_Q8_BATCH > 0 && LINEAR_Q8_BATCH%NUM_PCORE==0);
   assert(2*LINEAR_Q8_PCORE_BATCH <= LLM_GS);
   assert(sizeof(linear_q8_ws) <= SRAM_SIZE/2);
   assert(req->tokens >= 0 && req->N > 0 && req->D > 0 && req->GS > 0);
   assert(req->N%req->GS==0 && req->GS%(2*LLM_GS)==0);
   assert(req->D%VECTOR_WIDTH==0);

   ws=(linear_q8_ws *)((pid==0)?0:(SRAM_SIZE/2));

   groups=req->N/req->GS;
   factor=req->GS/LLM_GS;
   split=((req->D/2+MATMUL_BATCH-1)/MATMUL_BATCH)*MATMUL_BATCH;
   if(split > req->D)
      split=req->D;
   ystart=(pid==0)?0:split;
   ymax=(pid==0)?split:req->D;

   for(token=0,x_v=req->x_v,x_s=req->x_s,result=req->result;
       token < req->tokens;
       token+=LINEAR_Q8_BATCH,x_v+=LINEAR_Q8_BATCH*req->N*2,
       x_s+=LINEAR_Q8_BATCH*groups*2,result+=LINEAR_Q8_BATCH*req->D*4) {
      batchsz=req->tokens-token;
      if(batchsz > LINEAR_Q8_BATCH)
         batchsz=LINEAR_Q8_BATCH;
      full=batchsz/NUM_PCORE;
      tail=batchsz%NUM_PCORE;
      cores=(batchsz < NUM_PCORE)?batchsz:NUM_PCORE;

      for(y=ystart;y < ymax;y+=MATMUL_BATCH) {
         cnt=ymax-y;
         if(cnt > MATMUL_BATCH)
            cnt=MATMUL_BATCH;
         nth=cnt/VECTOR_WIDTH;
         s=y*LLM_GS;
         e=(y+cnt)*LLM_GS;

         if(req->bias) {
            >DTYPE(INT16)SCRATCH((uint32_t)ws->bias,2*MATMUL_BATCH)[0:2*cnt-1] <= DTYPE(INT16)MEM(req->bias,2*req->D)[2*y:2*(y+cnt)-1];
         }

         for(g=0;g < groups;g++)
         {
            >EXE_LOCKSTEP(linear_q8::matmul_begin,cores);
            ztaTaskYield();

            for(gs=0;gs < factor;gs+=2)
            {
               // '*' broadcasts the same DDR data; do not read it per core.
               >DTYPE(INT16)PCORE[*].THREAD[0:nth-1].linear_q8::w[0:LLM_GS-1][:] <= DTYPE(INT16)MEM(req->w_v,factor/2,groups,req->D*LLM_GS)[gs/2][g][s:e-1];

               // Full rounds use one transfer: token order is [local][core].
               if(full > 0) {
                  >FOR(L=0:full-1)
                  >  FOR(K=0:NUM_PCORE-1)
                  >     FOR(J=0:1)
                  >        FOR(I=0:VECTOR_WIDTH-1)
                  >           DTYPE(INT16)PCORE[K].linear_q8::x(LINEAR_Q8_PCORE_BATCH,2,VECTOR_WIDTH)[L][J][I] <=
                  >           DTYPE(INT16)MEM(x_v,batchsz,groups,req->GS)[0:full*NUM_PCORE-1][g][gs*LLM_GS:(gs+2)*LLM_GS-1];
               }
               if(tail > 0) {
                  >DTYPE(INT16)PCORE[0:tail-1].linear_q8::x(LINEAR_Q8_PCORE_BATCH,2,VECTOR_WIDTH)[full][:][:] <= DTYPE(INT16)MEM(x_v,batchsz,groups,req->GS)[full*NUM_PCORE:batchsz-1][g][gs*LLM_GS:(gs+2)*LLM_GS-1];
               }

               >EXE_LOCKSTEP(linear_q8::matmul,cores);
               if(gs==factor-2) {
                  >EXE_LOCKSTEP(linear_q8::matmul_end,cores);
               }
               ztaTaskYield();
            }

            // Gather only real tokens. Unused accumulators in a short final
            // batch never leave PCORE memory and need no padded DDR input.
            for(k=0,t=0;t < batchsz;k++,t+=NUM_PCORE) {
               nc=batchsz-t;
               if(nc > NUM_PCORE)
                  nc=NUM_PCORE;

               >DTYPE(INT16)SCRATCH((uint32_t)ws->s3,LINEAR_Q8_BATCH,MATMUL_BATCH,2)[t:t+nc-1][0:cnt-1][:] <= PACK32 DTYPE(INT16)PCORE[0:nc-1].THREAD[0:nth-1].linear_q8::w(LINEAR_Q8_PCORE_BATCH,2,VECTOR_WIDTH)[k][:][:];
            }

            >DTYPE(INT16)SCRATCH((uint32_t)ws->s1,MATMUL_BATCH)[0:cnt-1] <= DTYPE(INT16)MEM(req->w_s,groups,req->D)[g][y:y+cnt-1];

            >DTYPE(INT16)SCRATCH((uint32_t)ws->s2,LINEAR_Q8_BATCH)[0:batchsz-1] <= DTYPE(INT16)MEM(x_s,batchsz,groups)[:][g];

            for(z=0;z < batchsz;z++) {
               a_type=((g==0)?FPU_SET_M_VALUE:FPU_SET_M_ADDR)|FPU_SET_W_FP32;
               a=(uint32_t)((g==0)?0:ws->s4[z]);
               if(z==batchsz-1) {
                  >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],A=(a_type)a,c=(bfloat *)&ws->s2[z],x2=(float16 *)ws->s1,x1=(int32 *)ws->s3[z]);
               } else {
                  >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],A=(a_type)a,c=(bfloat *)&ws->s2[z],x2=(float16 *)ws->s1,x1=(int32 *)ws->s3[z])...;
               }
            }
            ztaTaskYield();
         }

         for(z=0,result2=result;z < batchsz;z++,result2+=req->D*4)
         {
            out=ws->s4[z];
            if(req->bias) {
               >FPU.V.MAC(N=cnt,y=(float *)ws->s3[z],A=(float *)ws->bias,x1=(float *)ws->s4[z]);
               if(req->scale != 1.0f) {
                  >FPU.V.MAC(N=cnt,y=(float *)ws->s4[z],x1=(float *)ws->s3[z],c=(float)req->scale);
               } else {
                  out=ws->s3[z];
               }
            } else if(req->scale != 1.0f) {
               >FPU.V.MAC(N=cnt,y=(float *)ws->s3[z],x1=(float *)ws->s4[z],c=(float)req->scale);
               out=ws->s3[z];
            }
            >DTYPE(INT16)MEM(result2,2*req->D)[2*y:2*(y+cnt)-1] <= DTYPE(INT16)SCRATCH((uint32_t)out,2*MATMUL_BATCH)[0:2*cnt-1];
         }
      }
   }
}


// --------------------------------------------------------------------------
// kernel_llm_linear_exe -- linear layer with INT8 weights and INT16 activations.
// T=tokens, G=N/GS. Buffer contracts:
//   x_v: INT16 [T][N], contiguous token rows.
//   x_s: BF16 [T][G], activation scales (NOT IEEE FP16).
//   w_v: signed INT8 logical [D][N], in the packed target layout below.
//   w_s: IEEE FP16 [G][D], weight scales (NOT BF16).
//   result: FP32 [T][D]. bias: optional FP32 [D]; NULL means zero.
//   scale: FP32 multiplier for the entire biased result. _req_id is unused.
//
// For t=0..T-1, o=0..D-1:
//   result[t,o] = scale * (bias[o] +
//     SUM(g=0..G-1) decode_BF16(x_s[t,g])*decode_FP16(w_s[g,o]) *
//       SUM(j=0..GS-1) x_v[t,g*GS+j]*qw[o,g*GS+j]).
// This is the same linear equation as INT16 linear, with a different weight
// integer width, scale format and physical packing. No activation is applied.
//
// Weight storage for V=LLM_GS=8: reinterpret w_v as packed 16-bit words of shape
// [GS/16][G][D/8][8][8]. Each word holds two adjacent input weights, low byte
// first, both signed. For n=g*GS+j and output o, the word is at
// [j/16][g][o/8][(j%16)/2][o%8]; choose B0 for even j, B1 for odd j.
// A conventional row-major INT8 matrix is not the required physical layout.
// The supplied FPU does not support IEEE FP16 subnormal weight-scale inputs.
//
// Requirements: four PCOREs, VECTOR_WIDTH=LLM_GS=8; T>=0; N,D,GS>0;
// N%GS==0, GS%16==0, D%8==0; configured batches/workspace fit local storage.
// The wrapper initializes the PCORE program and dispatches linear_q8 on both
// harts. A final BARRIER orders queued work; caller performs the host wait.
// --------------------------------------------------------------------------

void kernel_llm_linear_exe(
   int _req_id,
   int tokens,
   int N, // Input width per token
   int D, // Output width per token
   int GS, // Values per quantization group
   int16_t *x_v, // INT16 [tokens][N]
   float16_t *x_s, // BF16 [tokens][N/GS]
   int8_t *w_v, // Packed/reordered INT8 logical [D][N]
   float16_t *w_s, // IEEE FP16 [N/GS][D]
   float *result,
   float *bias,
   float scale
) {
   uint32_t resp;
   REQUEST req; 

   ztaInitPcore(zta_pcore_img);

   req.N = N;
   req.D = D;
   req.GS = GS;
   req.tokens = tokens;
   req.x_v = (unsigned int)x_v;
   req.x_s = (unsigned int)x_s;
   req.w_v = (unsigned int)w_v;
   req.w_s = (unsigned int)w_s;
   req.result = (unsigned int)result;
   req.bias = (unsigned int)bias;
   req.scale = scale;

   ztaDualHartExecute(linear_q8,&req);

   >BARRIER; 
}


// --------------------------------------------------------------------------
// Quantize/reorder workspace: raw stores a transposed-view DDR tile; tile is
// row-major [rows][32] in FP32. maxima/inverse/temp are FP32 per-row scratch.
// scales stores BF16; values stores row-major INT16; packed stores the same
// INT16 values rearranged for the INT16 linear worker. At most 32 rows are
// processed per tile; no full-matrix temporary or heap allocation is used.
// --------------------------------------------------------------------------

#define QUANTIZE_VIEW_ROWS 32

typedef struct {
   float raw[QUANTIZE_VIEW_ROWS*GS_DEFAULT];
   float tile[QUANTIZE_VIEW_ROWS*GS_DEFAULT];
   float maxima[QUANTIZE_VIEW_ROWS];
   float inverse[QUANTIZE_VIEW_ROWS];
   float temp[QUANTIZE_VIEW_ROWS];
   float16_t scales[QUANTIZE_VIEW_ROWS];
   int16_t values[QUANTIZE_VIEW_ROWS*GS_DEFAULT];
   int16_t packed[QUANTIZE_VIEW_ROWS*GS_DEFAULT];
} quantize_view_ws;


// --------------------------------------------------------------------------
// kernel_llm_quantize_reorder_strided -- FP32 matrix view -> target INT16/BF16.
// Inputs: N=columns per logical row, D=number of logical rows; DDR FP32 x.
//   X[d,n] = x[d*row_stride+n*col_stride], d=0..D-1, n=0..N-1.
//   row_stride and col_stride count FP32 elements, not bytes.
// Outputs: s is BF16 [G][D], G=N/32; q contains D*N reordered INT16 values.
// reqID is unused. q/s are caller-allocated DDR buffers.
//
// For every row d and group g=0..G-1:
//   a[d,g] = MAX(j=0..31) abs(X[d,32*g+j])
//   S[g,d] = decode_BF16(encode_BF16_FPU(a[d,g] * c))
//              where c=1.2208521548040e-4 ~= 1/8191
//   r[d,g] = reciprocal(S[g,d])  // estimate + three Newton-Raphson refinements
//   qlogical[d,32*g+j] = INT16_FPU(X[d,32*g+j] * r[d,g]), j=0..31.
// The stored scale is s[g*D+d]; dequantization is approximately
//   Xhat[d,32*g+j] = qlogical[d,32*g+j] * S[g,d].
// The reciprocal uses the STORED BF16 scale, not the unrounded FP32 a/8191.
// With the supplied FPU, BF16 storage keeps FP32's upper 16 bits; finite
// FP32-to-INT16 conversion truncates toward zero and saturates to +/-32767.
// There is no explicit all-zero-group or non-finite branch in this kernel;
// those cases follow the FPU's maximum/reciprocal/conversion behavior.
//
// For VECTOR_WIDTH=LLM_GS=8, q has physical shape [4][G][D/8][8][8]:
//   qlogical[d,n] -> q[ (n%32)/8 ][ n/32 ][ d/8 ][ n%8 ][ d%8 ].
// All divisions above are integer divisions. This is exactly the INT16 weight
// layout consumed by kernel_llm_linear_i16[_strided]_exe with GS=32.
//
// Supported views (asserted): N,D>0, N%32==0, D%VECTOR_WIDTH==0, GS_DEFAULT=32,
// and either col_stride==1 with row_stride>=N, or row_stride==1 with
// col_stride>=D. The second case loads contiguous columns then transposes
// in SCRATCH; arbitrary doubly-strided views are not supported.
// For K: use logical rows=tokens, columns=head channels, strides=(model_width,1).
// For V^T: use logical rows=head channels, columns=tokens, strides=(1,model_width).
// The caller selects the head's base pointer. Up to 32 rows x 32 inputs are
// loaded, quantized and reordered per tile. Final BARRIER orders accelerator
// work; the caller still waits before reading/reusing the output on CPU.
// --------------------------------------------------------------------------

void kernel_llm_quantize_reorder_strided(int reqID,int N,int D,
       const float *x,float16_t *s,int16_t *q,int row_stride,int col_stride)
{
   quantize_view_ws *ws=0;
   int d,k,rows,count;

   assert(N > 0 && D > 0 && GS_DEFAULT == 32);
   assert(N % GS_DEFAULT == 0 && D % VECTOR_WIDTH == 0);
   assert(QUANTIZE_VIEW_ROWS % VECTOR_WIDTH == 0);
   assert(GS_DEFAULT % LLM_GS == 0);
   assert(sizeof(quantize_view_ws) <= SRAM_SIZE);
   assert((col_stride == 1 && row_stride >= N) ||
          (row_stride == 1 && col_stride >= D));
   (void)reqID;

   for(d=0;d < D;d+=QUANTIZE_VIEW_ROWS) {
      rows=D-d;
      if(rows > QUANTIZE_VIEW_ROWS)
         rows=QUANTIZE_VIEW_ROWS;
      count=rows*GS_DEFAULT;
      for(k=0;k < N/GS_DEFAULT;k++) {
         if(col_stride == 1) {
            // K: load contiguous channel segments from strided token rows.
            > DTYPE(INT16)SCRATCH((uint32_t)ws->tile,rows,GS_DEFAULT,2)[:][:][:] <= DTYPE(INT16)MEM((uint32_t)x,D,row_stride,2)[d:d+rows-1][k*GS_DEFAULT:(k+1)*GS_DEFAULT-1][:];
         } else {
            // V: read contiguous channels first, then transpose in SCRATCH.
            >DTYPE(INT16)SCRATCH((uint32_t)ws->raw,GS_DEFAULT,rows,2)[:][:][:] <= DTYPE(INT16)MEM((uint32_t)x,N,col_stride,2)[k*GS_DEFAULT:(k+1)*GS_DEFAULT-1][d:d+rows-1][:];
            >BARRIER;
            >FOR(I=0:GS_DEFAULT-1)
            >  FOR(J=0:rows-1)
            >     DTYPE(INT16)SCRATCH((uint32_t)ws->tile,rows,GS_DEFAULT,2)[J][I][:] <= 
            >DTYPE(INT16)SCRATCH((uint32_t)ws->raw,GS_DEFAULT,rows,2)[:][:][:];
         }
         >BARRIER;

         // Same group-32 INT16/BF16 arithmetic as kernel_llm_quantize_exe.
         > FPU.V.MAX.ABS(N=count,y=(float *)ws->maxima,x=(float *)ws->tile,g=31)...;
         > FPU.V.MAC(N=rows,y=(bfloat *)ws->scales,x1=(float *)ws->maxima,x2=(float)1.2208521548040e-4);
         reciprocal(rows,(float *)ws->scales,FPU_SET_W_BFLOAT|FPU_SET_M_ADDR,ws->inverse,ws->temp);
         > FPU.V.MAC(R=rows-1,N=GS_DEFAULT,y=(int16 *)ws->values:GS_DEFAULT*2,c=(float *)ws->inverse:4,x1=(float *)ws->tile:GS_DEFAULT*4);
         >BARRIER;

         >FOR(M=0:rows/VECTOR_WIDTH-1)
         >  FOR(L=0:VECTOR_WIDTH-1)
         >     FOR(J=0:GS_DEFAULT/LLM_GS-1)
         >        FOR(I=0:LLM_GS-1)
         >           DTYPE(INT16)SCRATCH((uint32_t)ws->packed,GS_DEFAULT/LLM_GS,rows/VECTOR_WIDTH,LLM_GS,VECTOR_WIDTH)[J][M][I][L] <=
         >           DTYPE(INT16)SCRATCH((uint32_t)ws->values,rows/VECTOR_WIDTH,VECTOR_WIDTH,GS_DEFAULT/LLM_GS,LLM_GS)[:][:][:][:];
         >BARRIER;

         > DTYPE(INT16)MEM((uint32_t)q,GS_DEFAULT/LLM_GS,N/GS_DEFAULT,D/VECTOR_WIDTH,LLM_GS,VECTOR_WIDTH)[:][k][d/VECTOR_WIDTH:(d+rows)/VECTOR_WIDTH-1][:][:] <=
         > DTYPE(INT16)SCRATCH((uint32_t)ws->packed,GS_DEFAULT/LLM_GS,rows/VECTOR_WIDTH,LLM_GS,VECTOR_WIDTH)[:][:][:][:];
         
         > DTYPE(INT16)MEM((uint32_t)s,N/GS_DEFAULT,D)[k][d:d+rows-1] <= DTYPE(INT16)SCRATCH((uint32_t)ws->scales,rows)[:];
         >BARRIER;
      }
   }
   >BARRIER;
}

// --------------------------------------------------------------------------
// kernel_llm_f32_pixel_shuffle_exe
//
// Spatial-to-channel merge, without arithmetic. Let small=grid/scale.
// y[gy,gx,(dy*scale+dx)*width+c] = x[gy*scale+dy,gx*scale+dx,c],
// for gy/gx=0..small-1, dy/dx=0..scale-1 and c=0..width-1.
// Input shape [grid][grid][width]; output [small][small][width*scale^2].
// Transfer adjacent patches together through SCRATCH, with no CPU copy.
// Spatial-to-channel merge (space-to-depth), not arithmetic interpolation.
// Input FP32 x[grid][grid][width]; output FP32 y[S][S][width*scale^2],
// where S=grid/scale. Require positive dimensions, grid divisible by scale,
// and 4*width*scale bytes fitting SCRATCH for the copied strip.
// For gy,gx=0..S-1, dy,dx=0..scale-1, c=0..width-1:
//   y[gy,gx,(dy*scale+dx)*width+c]=x[gy*scale+dy,gx*scale+dx,c].
// Total scalar count is unchanged. Caller supplies a separate output buffer;
// this reorder is not generally safe in place. reqId is unused.
// --------------------------------------------------------------------------

void kernel_llm_f32_pixel_shuffle_exe(int reqId,int grid,int width,int scale,
                                       const float *x,float *y) 
{
   int x1,y1;
   int x2,y2;
   float *src;
   float *dst;
   int small = grid / scale;
   int merged_width = width * scale * scale;
   
   for (int gy = 0; gy < small; gy++) {
      for (int gx = 0; gx < small; gx++) {
         for (int dy = 0; dy < scale; dy++) {
            
            src = x + ((gy * scale + dy) * grid + gx * scale) * width;
            
            dst = y + (gy * small + gx) * merged_width + (dy * scale) * width;

            >DTYPE(INT16)SCRATCH(0,2*width*scale)[:] <= DTYPE(INT16) MEM((uint32_t)src,scale,2*width)[0:scale-1][0:2*width-1];

            >BARRIER;
            
            >DTYPE(INT16)MEM((uint32_t)dst,scale,2*width)[:][:] <= DTYPE(INT16)SCRATCH(0,2*width*scale)[:];

            >BARRIER;
         }
      }
   }
   >BARRIER;
}


