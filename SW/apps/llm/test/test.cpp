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

// Testing LLM kernel functions by comparing results against reference implementation of
// the same kernel functions

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include "src/soc.h"
#include "base/zta.h"
#include "base/util.h"
#include "base/tensor.h"
#include "apps/llm/gguf/gguf.h"
#include "apps/llm/gguf/zuf.h"
#include "apps/llm/reference/llm_ref.h"
#include "apps/llm/kernels/llm_m.h"

// Use the native weight layout for the selected kernel.
static const bool reorder_weights = (LLM_WEIGHT_LAYOUT == LLM_LAYOUT_PCORE);

#include "tests/test.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>

//-------------------------
// Verify results between kernel_llm_dot_product_exe and kernel_ref_llm_dot_product_exe
//---------------------------

static void test_llm_dot_product()
{
   int N=64;
   int K;
   int x2_dim=192;
   float16_t *x1,*x2,*y,*y2;
   int x1sz,x2sz,ysz;
   static int seed=0;

   seed=0;
   for(K=1;K < 1024;K++) {
   seed++;
   seed = (seed%7);
   x1sz = N;
   x2sz = K*x2_dim+N;
   ysz = K;
   x1 = (float16_t *)malloc(sizeof(float16_t)*x1sz);
   x2 = (float16_t *)malloc(sizeof(float16_t)*x2sz);
   y = (float16_t *)malloc(sizeof(float16_t)*ysz);
   y2 = (float16_t *)malloc(sizeof(float16_t)*ysz);

   for(int i=0;i < x1sz;i++)
      x1[i] = F2BF((float)(i+seed));
   for(int i=0;i < x2sz;i++)
      x2[i] = F2BF((float)((i+seed)%x2_dim));

   kernel_ref_llm_dot_product_exe(0,N,K,x1,x2,x2_dim,y,1.0);

   FLUSH_DATA_CACHE();
   kernel_llm_dot_product_exe(0,N,K,x1,x2,x2_dim,y2,1.0);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < ysz;i++)
   {
      if(y[i] != y2[i]) {
         TEST_FAIL();
      }
   }
   free(x1);
   free(x2);
   free(y);
   free(y2);

   }
}

//-----------------
// Verify results between kernel_llm_dot_product2_exe and kernel_ref_llm_dot_product2_exe
//------------------

static void test_llm_dot_product2()
{
   int N=64;
   int K=0;
   int x2_dim=192;
   float16_t *x1,*x2,*y,*y2;
   int x1sz,x2sz,ysz;
   static int seed=0;

   seed=0;
   for(K=1;K < 1024;K++) {
   seed++;
   seed = (seed%7);
   x1sz = K;
   x2sz = K*x2_dim+N;
   ysz = N;
   x1 = (float16_t *)malloc(sizeof(float16_t)*x1sz);
   x2 = (float16_t *)malloc(sizeof(float16_t)*x2sz);
   y = (float16_t *)malloc(sizeof(float16_t)*ysz);
   y2 = (float16_t *)malloc(sizeof(float16_t)*ysz);

   for(int i=0;i < x1sz;i++)
      x1[i] = F2BF((float)(i+seed));
   for(int i=0;i < x2sz;i++)
      x2[i] = F2BF((float)((i+seed)%x2_dim));

   kernel_ref_llm_dot_product2_exe(0,N,K,x1,x2,x2_dim,y);

   FLUSH_DATA_CACHE();

   kernel_llm_dot_product2_exe(0,N,K,x1,x2,x2_dim,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < ysz;i++)
   {
      if(y[i] != y2[i]) {
         TEST_FAIL();
      }
   }
   free(x1);
   free(x2);
   free(y);
   free(y2);

   }
}

//---------------
// Verify results between kernel_llm_sine_exe and kernel_ref_llm_sine_exe
//----------------

void test_llm_sine() {
   float *x,*y,*y2;
   int N=288;
   float min=-50.0;
   float max=50.0;
   float step;
   float scale=1.0;
   float diff;
   float error;

   x = (float *)malloc(sizeof(float)*N);
   y = (float *)malloc(sizeof(float)*N);
   y2 = (float *)malloc(sizeof(float)*N);

   for(max=1.0;max <= 50.0;max += 1.0)
   {
   min = -max;
   step = (max - min)/(float)N;

   for(int i=0;i < N;i++) {
      x[i] = (float)i * step + min;
   }

   kernel_ref_llm_sine_exe(0,N,x,scale,y);

   FLUSH_DATA_CACHE();

   kernel_llm_sine_exe(0,N,x,scale,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      if(y[i] != y2[i]) {
         diff = y[i]-y2[i];
         error = diff/y[i];
         if(error >= 0.002) {
            TEST_FAIL();
         }
      }
   }
   }
   free(x);
   free(y);
   free(y2);
}

//---------------
// Verify results between kernel_llm_cosine_exe and kernel_ref_llm_cosine_exe
//---------------

void test_llm_cosine() {
   float *x,*y,*y2;
   int N=288;
   float min=-50.0;
   float max=50.0;
   float step;
   float scale=1.0;
   float diff;
   float error;

   x = (float *)malloc(sizeof(float)*N);
   y = (float *)malloc(sizeof(float)*N);
   y2 = (float *)malloc(sizeof(float)*N);

   for(max=1.0;max <= 50.0;max += 1.0)
   {
   min = -max;
   step = (max - min)/(float)N;

   for(int i=0;i < N;i++) {
      x[i] = (float)i * step + min;
   }

   kernel_ref_llm_cosine_exe(0,N,x,scale,y);

   FLUSH_DATA_CACHE();

   kernel_llm_cosine_exe(0,N,x,scale,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      if(y[i] != y2[i]) {
         diff = y[i]-y2[i];
         error = diff/y[i];
         if(error >= 0.0025) {
            TEST_FAIL();
         }
      }
   }
   }
   free(x);
   free(y);
   free(y2);
}

//-------------------
// Verify results between kernel_llm_rope_exe and kernel_ref_llm_rope_exe
//--------------------

void test_llm_rope() {
   float *fcr,*fci;
   float16_t *v,*y,*y2;
   float y_expect,y_got;
   int N=192;

   fcr = (float *)malloc(sizeof(float)*N);
   fci = (float *)malloc(sizeof(float)*N);
   v = (float16_t *)malloc(sizeof(float16_t)*2*N);
   y = (float16_t *)malloc(sizeof(float16_t)*2*N);
   y2 = (float16_t *)malloc(sizeof(float16_t)*2*N);

   randInit(1234);

   for(int i=0;i < N;i++) {
      fcr[i] = randGen();
      if(randGen() >= 0.5)
         fcr[i] = -fcr[i];
      fci[i] = randGen();
      if(randGen() >= 0.5)
         fci[i] = -fci[i];
   }
   for(int i=0;i < 2*N;i++)
      v[i] = F2BF((float)(i%11));

   kernel_ref_llm_rope_exe(0,N,fcr,fci,v,y);

   FLUSH_DATA_CACHE();

   kernel_llm_rope_exe(0,N,fcr,fci,v,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < 2*N;i++) {
      y_expect = BF2F(y[i]);
      y_got = BF2F(y2[i]);
      if(y_expect != y_got) {
         TEST_FAIL();
      }
   }
   free(fcr);
   free(fci);
   free(v);
   free(y);
   free(y2);
}

//------------------------
// Verify results between kernel_llm_rms_exe and kernel_ref_llm_rms_exe
//------------------------

void test_llm_rms() {
   int N=576;
   float f;
   float16_t *x;
   float *w;
   float16_t *o,*o2;
   float y_expect,y_got;

   randInit(1234);

   x = (float16_t *)malloc(sizeof(float16_t)*N);
   w = (float *)malloc(sizeof(float)*N);
   o = (float16_t *)malloc(sizeof(float16_t)*N);
   o2 = (float16_t *)malloc(sizeof(float16_t)*N);

   for(int j=0;j < 2;j++) {
      for(int i=0;i < N;i++) {
         f = randGen();
         if(j==0)
            x[i] = F2BF(f);
         else
            x[i] = F2FP16(f);
         f = randGen();
         w[i] = f;
      }

      kernel_ref_llm_rms_exe(0,N,1.0/(float)N,x,(j==0)?false:true,o,w);

      kernel_llm_rms_exe(0,N,1.0/(float)N,x,(j==0)?false:true,o2,w);

      kernel_llm_done();

      FLUSH_DATA_CACHE();

      for(int i=0;i < N;i++) {
         y_expect = BF2F(o[i]);
         y_got = BF2F(o2[i]);
         if(y_expect != y_got) {
            TEST_FAIL();
         }
      }
   }
   free(x);
   free(w);
   free(o);
   free(o2);
}

//-----------------
// Verify results between kernel_llm_residual_exe and kernel_ref_llm_residual_exe
//------------------

void test_llm_residual() {
   int N=576;
   float f;
   float16_t *x,*xb;
   float16_t *y,*y2;
   float y_expect,y_got;

   randInit(1234);

   x = (float16_t *)malloc(sizeof(float16_t)*N);
   xb = (float16_t *)malloc(sizeof(float16_t)*N);
   y = (float16_t *)malloc(sizeof(float16_t)*N);
   y2 = (float16_t *)malloc(sizeof(float16_t)*N);

   for(int j=0;j < 2;j++) {
      for(int i=0;i < N;i++) {
         f = randGen();
         if(j==0)
            x[i] = F2BF(f);
         else
            x[i] = F2FP16(f);
         f = randGen();
         if(j==0)
            xb[i] = F2BF(f);
         else
            xb[i] = F2FP16(f);
      }

      kernel_ref_llm_residual_exe(0,N,x,(j==0)?false:true,y,xb);

      kernel_llm_residual_exe(0,N,x,(j==0)?false:true,y2,xb);

      kernel_llm_done();

      FLUSH_DATA_CACHE();

      for(int i=0;i < N;i++) {
         y_expect = BF2F(y[i]);
         y_got = BF2F(y2[i]);
         if(y_expect != y_got) {
            TEST_FAIL();
         }
      }
   }
   free(x);
   free(xb);
   free(y);
   free(y2);
}

void test_llm_f32_residual() {
   int N=1024*768;
   float f;
   float err;
   float *x,*xb;
   float *y,*y2;
   float y_expect,y_got;

   randInit(1234);

   x = (float *)malloc(sizeof(float)*N);
   xb = (float *)malloc(sizeof(float)*N);
   y = (float *)malloc(sizeof(float)*N);
   y2 = (float *)malloc(sizeof(float)*N);
   assert(x && xb && y && y2);

   for(int i=0;i < N;i++) {
      f = randGen();
      x[i] = f;
      f = randGen();
      xb[i] = f;
   }

   kernel_ref_llm_f32_residual_exe(0,N,x,y,xb);

   FLUSH_DATA_CACHE();

   kernel_llm_f32_residual_exe(0,N,x,y2,xb);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = y[i];
      y_got = y2[i];
      err = fabs(y_expect-y_got);
      if(!(err <= 1e-6)) {
         TEST_FAIL();
      }
   }
   free(x);
   free(xb);
   free(y);
   free(y2);
}

//---------------------
// Verify results between kernel_llm_SwiGLU_exe and kernel_ref_llm_SwiGLU_exe
//----------------------

void test_llm_SwiGLU() {
   int N=1536;
   float f;
   float16_t *hb[2];
   float16_t *hb2[2];
   float y_expect,y_got;
   float min=-30.0;
   float max=+50.0;
   float range;

   randInit(1234);

   hb[0] = (float16_t *)malloc(sizeof(float16_t)*N);
   hb2[0] = (float16_t *)malloc(sizeof(float16_t)*N);
   hb[1] = (float16_t *)malloc(sizeof(float16_t)*N);
   hb2[1] = (float16_t *)malloc(sizeof(float16_t)*N);

   range = max - min;
   for(int i=0;i < N;i++) {
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else {
         f = randGen();
         f = min + (f * range);
      }
      hb[0][i] = F2BF(f);
      f = randGen();
      hb2[0][i] = F2BF(f);
      hb[1][i] = hb[0][i];
      hb2[1][i] = hb2[0][i];
   }

   kernel_ref_llm_SwiGLU_exe(0,hb[0],hb2[0],N);

   kernel_llm_SwiGLU_exe(0,hb[1],hb2[1],N);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = BF2F(hb[0][i]);
      y_got = BF2F(hb[1][i]);
      if(y_expect != y_got) {
         TEST_FAIL();
      }
   }
   free(hb[0]);
   free(hb2[0]);
   free(hb[1]);
   free(hb2[1]);
}

//---------------------
// Verify results between kernel_llm_SwiGLU_exe and kernel_ref_llm_SwiGLU_exe
//----------------------

void test_llm_f32_SwiGLU() {
//   int N=1024*1024;
   int N=3145728;
   float f;
   float *hb[2];
   float *hb2[2];
   float y_expect,y_got;
   float min=-30.0;
   float max=+50.0;
   float range;

   randInit(1234);

   hb[0] = (float *)malloc(sizeof(float)*N);
   hb2[0] = (float *)malloc(sizeof(float)*N);
   hb[1] = (float *)malloc(sizeof(float)*N);
   hb2[1] = (float *)malloc(sizeof(float)*N);

   range = max - min;
   for(int i=0;i < N;i++) {
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else {
         f = randGen();
         f = min + (f * range);
      }
      hb[0][i] = f;
      f = randGen();
      hb2[0][i] = f;
      hb[1][i] = hb[0][i];
      hb2[1][i] = hb2[0][i];
   }

   kernel_ref_llm_f32_SwiGLU_exe(0,hb[0],hb2[0],N);

   kernel_llm_f32_SwiGLU_exe(0,hb[1],hb2[1],N);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = hb[0][i];
      y_got = hb[1][i];
      if( fabs(y_expect-y_got) >= 8e-6) {
         TEST_FAIL();
      }
   }
   free(hb[0]);
   free(hb2[0]);
   free(hb[1]);
   free(hb2[1]);
}

//-------------------
// Verify results between kernel_llm_softmax_exe and kernel_ref_llm_softmax_exe
//-------------------

void test_llm_softmax() {
   int N=1024;
   float f;
   float err;
   float16_t *x0,*x1;
   float *xin;
   float y_expect,y_got;
   float min=-100.0;
   float max=100.0;
   float range;

   randInit(1234);

   x0 = (float16_t *)malloc(sizeof(float16_t)*N);
   x1 = (float16_t *)malloc(sizeof(float16_t)*N);
   xin = (float *)malloc(sizeof(float)*N);

   range = max - min;
   for(int i=0;i < N;i++) {
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else {
         f = randGen();
         f = min + (f * range);
      }
      x0[i] = F2BF(f);
      x1[i] = F2BF(f);
      xin[i] = f;
   }

   kernel_ref_llm_softmax_exe(x0,N);

   kernel_llm_softmax_exe(x1,N);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = BF2F(x0[i]);
      y_got = BF2F(x1[i]);
      if(y_expect != y_got) {
         err = y_expect-y_got;
         err = ABS(err);
         if(err > 2e-6)
         {
            TEST_FAIL();
         }
      }
   }
   free(x0);
   free(x1);
   free(xin);
}

//-------------------
// Verify results between kernel_llm_softmax_exe and kernel_ref_llm_softmax_exe
//-------------------

void test_llm_f32_softmax() {
   int N=1024;
   float f;
   float err;
   float *x0,*x1;
   float *xin;
   float y_expect,y_got;
   float min=-100.0;
   float max=100.0;
   float range;

   randInit(1234);

   x0 = (float *)malloc(sizeof(float)*N);
   x1 = (float *)malloc(sizeof(float)*N);
   xin = (float *)malloc(sizeof(float)*N);

   range = max - min;
   for(int i=0;i < N;i++) {
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else {
         f = randGen();
         f = min + (f * range);
      }
      x0[i] = f;
      x1[i] = f;
      xin[i] = f;
   }

   kernel_ref_llm_f32_softmax_exe(x0,N);

   kernel_llm_f32_softmax_exe(x1,N);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = x0[i];
      y_got = x1[i];
      if(y_expect != y_got) {
         err = y_expect-y_got;
         err = ABS(err);
         if(err > 2e-6)
         {
            TEST_FAIL();
         }
      }
   }
   free(x0);
   free(x1);
   free(xin);
}

//---------------------
// Verify results between kernel_llm_f32_gelu_exe and kernel_ref_llm_f32_gelu_exe
//---------------------

#define GELU_ABS_ERROR_THRESHOLD 1e-5f

void test_llm_f32_gelu() {
   int N=1000;
   float f;
   float err;
   float *x0,*x1;
   float *xin;
   float y_expect,y_got;
   float min=-10.0f;
   float max=10.0f;
   float range;

   randInit(1234);

   x0 = (float *)malloc(sizeof(float)*N);
   x1 = (float *)malloc(sizeof(float)*N);
   xin = (float *)malloc(sizeof(float)*N);
   if(!x0 || !x1 || !xin) {
      free(x0);
      free(x1);
      free(xin);
      TEST_FAIL();
   }

   range = max - min;
   for(int i=0;i < N;i++) {
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else if(i==1)
         f = 0.0f; // Check zero explicitly
      else {
         f = randGen();
         f = min + (f * range);
      }
      x0[i] = f;
      x1[i] = f;
      xin[i] = f;
   }

   kernel_ref_llm_f32_gelu_exe(x0,N);

   FLUSH_DATA_CACHE();

   kernel_llm_f32_gelu_exe(x1,N);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = x0[i];
      y_got = x1[i];
      err = fabsf(y_expect-y_got);
      // This comparison also treats NaN and infinity errors as failures.
      if(!(err <= GELU_ABS_ERROR_THRESHOLD)) {
         TEST_FAIL();
      }
   }
   free(x0);
   free(x1);
   free(xin);
}

//---------------------
// Verify results between kernel_llm_quantize_exe and kernel_ref_llm_quantize_exe
//---------------------

void test_llm_quantize() {
   int N=1024;
   float f;
   volatile float16_t *x,*s,*s2;
   volatile int16_t *q,*q2;
   float y_expect,y_got;
   float min=-512.0;
   float max=+4000.0;

   float range;

   randInit(1234);

   x = (volatile float16_t *)malloc(sizeof(float16_t)*N);
   s = (volatile float16_t *)malloc(sizeof(float16_t)*N);
   s2 = (volatile float16_t *)malloc(sizeof(float16_t)*N);
   q = (volatile int16_t *)malloc(sizeof(int16_t)*N);
   q2 = (volatile int16_t *)malloc(sizeof(int16_t)*N);

   memset((void *)x,0,sizeof(float16_t)*N);
   memset((void *)s,0,sizeof(float16_t)*N);
   memset((void *)s2,0,sizeof(float16_t)*N);
   memset((void *)q,0,sizeof(float16_t)*N);
   memset((void *)q2,0,sizeof(float16_t)*N);

   range = max - min;
   for(int i=0;i < N;i++) {
      float f;
      if(i==0)
         f = min; // Make sure we cover the lowest value
      else if(i==(N-1))
         f = max; // Make sure we cover the highest value
      else
      {
         f = randGen();
         f = min + (f * range);
      }
      x[i] = F2BF(f);
   }

   FLUSH_DATA_CACHE();

   kernel_ref_llm_quantize_exe(0,N,(void *)x,TensorDataTypeBFLOAT,(float16_t *)s,(int16_t *)q);

   kernel_llm_quantize_exe(0,N,(float16_t *)x,TensorDataTypeBFLOAT,(float16_t *)s2,(int16_t *)q2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < N;i++) {
      y_expect = BF2F(s[i]);
      y_got = BF2F(s2[i]);
      if(y_expect != y_got) {
         TEST_FAIL();
      }
      if(ABS(q[i]-q2[i]) > 1)
      {
         TEST_FAIL();
      }
   }
   free((void *)x);
   free((void *)s);
   free((void *)s2);
   free((void *)q);
   free((void *)q2);
}

//--------------
// Verify results between kernel_llm_quantize_exe and kernel_ref_llm_quantize_exe
//---------------

void test_llm_matmul_q4() {
   int N=576;
   int D=1536;
   int16_t *x_v;
   float16_t *x_s;
   float16_t *y;
   float16_t *y2;
   float *w;
   float16_t *x;
   static GGUF gguf;
   float w_lo=-1.0;
   float w_range = 2.0;
   float x_lo = -20.0;
   float x_range = 100.0;
   float y_expect,y_got;

   randInit(1234);

   x = (float16_t *)malloc(sizeof(float16_t)*N);
   memset(x,0,sizeof(float16_t)*N);
   x_v = (int16_t *)malloc(sizeof(int16_t)*N);
   memset(x_v,0,sizeof(int16_t)*N);
   x_s = (float16_t *)malloc(sizeof(float16_t)*N/32);
   memset(x_s,0,sizeof(float16_t)*N/32);
   w = (float *)malloc(N*D*sizeof(float));
   memset(w,0,N*D*sizeof(float));
   y = (float16_t *)malloc(sizeof(float16_t)*D);
   memset(y,0,sizeof(float16_t)*D);
   y2 = (float16_t *)malloc(sizeof(float16_t)*D);
   memset(y2,0,sizeof(float16_t)*D);

   // Generate random activation
   for(int i=0;i < N;i++) {
      x[i] = F2BF(x_lo+x_range*randGen());
   }
   kernel_ref_llm_quantize_exe(0,N,x,TensorDataTypeBFLOAT,x_s,x_v);

   // Generate random weight
   for(int i=0;i < N*D;i++) {
      w[i] = w_lo+w_range*randGen();
   }

   gguf.quantize(w,N*D,N,D,false,ZUF_QUANT_INT4);

   kernel_ref_llm_matmul_q4_exe(0,N,D,32,x_v,x_s,gguf.m_qq,gguf.m_qs,y);

   gguf.quantize(w,N*D,N,D,reorder_weights,ZUF_QUANT_INT4);

   kernel_llm_matmul_q4_exe(0,N,D,32,x_v,x_s,gguf.m_qq,gguf.m_qs,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < D;i++) {
      y_expect = BF2F(y[i]);
      y_got = BF2F(y2[i]);
      if(y_expect != y_got) {
         TEST_FAIL();
      }
   }

   free(x);
   free(x_v);
   free(x_s);
   free(w);
   free(y);
   free(y2);
}

//----------------
// Verify results between kernel_llm_matmul_q8_exe and kernel_ref_llm_matmul_q8_exe
//----------------

void test_llm_matmul_q8() {
//   int N=576;
//   int D=1536;
   int N=2048*8;
   int D=576;
   int16_t *x_v;
   float16_t *x_s;
   float16_t *y;
   float16_t *y2;
   float *w;
   float16_t *x;
   static GGUF gguf;
   float w_lo=-1.0;
   float w_range = 2.0;
   float x_lo = -20.0;
   float x_range = 100.0;
   float y_expect,y_got,error;

   randInit(1234);

   x = (float16_t *)malloc(sizeof(float16_t)*N);
   memset(x,0,sizeof(float16_t)*N);
   x_v = (int16_t *)malloc(sizeof(int16_t)*N);
   memset(x_v,0,sizeof(int16_t)*N);
   x_s = (float16_t *)malloc(sizeof(float16_t)*N/32);
   memset(x_s,0,sizeof(float16_t)*N/32);
   w = (float *)malloc(N*D*sizeof(float));
   memset(w,0,N*D*sizeof(float));
   y = (float16_t *)malloc(sizeof(float16_t)*D);
   memset(y,0,sizeof(float16_t)*D);
   y2 = (float16_t *)malloc(sizeof(float16_t)*D);
   memset(y2,0,sizeof(float16_t)*D);

   // Generate random activation
   for(int i=0;i < N;i++) {
      x[i] = F2BF(x_lo+x_range*randGen());
   }
   kernel_ref_llm_quantize_exe(0,N,x,TensorDataTypeBFLOAT,x_s,x_v);

   // Generate random weight
   for(int i=0;i < N*D;i++) {
      w[i] = w_lo+w_range*randGen();
   }

   gguf.quantize(w,N*D,N,D,false,ZUF_QUANT_INT8);

   kernel_ref_llm_matmul_q8_exe(0,N,D,32,x_v,x_s,gguf.m_qq,gguf.m_qs,y);

   gguf.quantize(w,N*D,N,D,reorder_weights,ZUF_QUANT_INT8);

   kernel_llm_matmul_q8_exe(0,N,D,32,x_v,x_s,gguf.m_qq,gguf.m_qs,y2);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < D;i++) {
      y_expect = BF2F(y[i]);
      y_got = BF2F(y2[i]);
      if(y_expect==0)
         error = ABS(y_got);
      else
         error = ABS(y_expect-y_got)/y_expect;
      if(!(y_expect == y_got || error < 0.006)) {
         TEST_FAIL();
      }
   }

   free(x);
   free(x_v);
   free(x_s);
   free(w);
   free(y);
   free(y2);
}

void test_llm_linear() {
//   int N=576;
//   int D=1536;

   int N;
   int D;
   int TOKENS=2;
   int16_t *x_v;
   float16_t *x_s;
   float16_t *y;
   float *y2;
//   float16_t *y16;
   float *y32;
   float *w;
   float *x;
   float *bias;
   static GGUF gguf;
   float w_lo=-1.0;
   float w_range = 2.0;
   float bias_lo=-1.0;
   float bias_range = 2.0;
   float x_lo = -20.0;
   float x_range = 100.0;
   float y_expect,y_got,error;
   float total_error;
   static int turn=0;

   if((turn%2)==0) {
      N=64;
      D=1024;
   } else {
      N=12288;
      D=576;
   }
   turn++;

   randInit(1234);

   x = (float *)malloc(sizeof(float)*N*TOKENS);
   memset(x,0,sizeof(float)*N*TOKENS);
   x_v = (int16_t *)malloc(sizeof(int16_t)*N*TOKENS);
   memset(x_v,0,sizeof(int16_t)*N*TOKENS);
   x_s = (float16_t *)malloc(sizeof(float16_t)*(N*TOKENS)/32);
   memset(x_s,0,sizeof(float16_t)*(N*TOKENS)/32);
   w = (float *)malloc(N*D*sizeof(float));
   memset(w,0,N*D*sizeof(float));
   y = (float16_t *)malloc(sizeof(float16_t)*D*TOKENS);
   memset(y,0,sizeof(float16_t)*D*TOKENS);
   y2 = (float *)malloc(sizeof(float)*D*TOKENS);
   memset(y2,0,sizeof(float)*D*TOKENS);
   y32 = (float *)malloc(sizeof(float)*D*TOKENS);
   memset(y32,0xff,sizeof(float)*D*TOKENS);
//   y16 = (float16_t *)malloc(sizeof(float16_t)*D*TOKENS);
//   memset(y16,0,sizeof(float16_t)*D*TOKENS);
   bias = (float *)malloc(sizeof(float)*D);
   memset(bias,0,sizeof(float)*D);

   // Generate random activation
   for(int i=0;i < (N*TOKENS);i++) {
      x[i] = x_lo+x_range*randGen();
   }

   // Generate random weight
   for(int i=0;i < N*D;i++) {
      w[i] = w_lo+w_range*randGen();
   }

   // Generate random bias
   for(int i=0;i < D;i++) {
      bias[i] = bias_lo+bias_range*randGen();
   }

   gguf.quantize(w,N*D,N,D,false,ZUF_QUANT_INT8);

   kernel_ref_llm_quantize_exe(0,N*TOKENS,x,TensorDataTypeFloat32,x_s,x_v);

   kernel_ref_llm_linear_exe(0,TOKENS,N,D,32,x_v,x_s,(int8_t *)gguf.m_qq,gguf.m_qs,y32,bias,2.0f);

   gguf.quantize(w,N*D,N,D,reorder_weights,ZUF_QUANT_INT8);

   FLUSH_DATA_CACHE();

   kernel_llm_quantize_exe(0,N*TOKENS,x,TensorDataTypeFloat32,x_s,x_v);

   kernel_llm_done();

   kernel_llm_linear_exe(0,TOKENS,N,D,32,x_v,x_s,(int8_t *)gguf.m_qq,gguf.m_qs,y2,bias,2.0f);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < (D*TOKENS);i++) {
      y_expect = y32[i];
      y_got = y2[i];
//      y_got = BF2F(y16[i]);
      if(y_expect==0)
         error = ABS(y_got);
      else
         error = ABS((y_expect-y_got)/y_expect);
      if(!(error <= 0.01f)) {
         TEST_FAIL();
      }
   }
   free(x);
   free(x_v);
   free(x_s);
   free(w);
   free(y);
   free(y2);
   free(y32);
   free(bias);
}

void test_llm_i16_linear() {
//   int N=576;
//   int D=1536;

   int N;
   int D;
   int TOKENS=2;
   int16_t *x_v;
   float16_t *x_s;
   float16_t *y;
   float *y2;
   float *y32;
   float *w;
   float *x;
   float *bias;
   static GGUF gguf;
   float w_lo=-1.0;
   float w_range = 2.0;
   float bias_lo=-1.0;
   float bias_range = 2.0;
   float x_lo = -20.0;
   float x_range = 100.0;
   float y_expect,y_got,error;
   float total_error;
   static int turn=0;

   if((turn%2)==0) {
      N=64;
      D=1024;
   } else {
      N=12288;
      D=576;
   }
   turn++;

   randInit(1234);

   x = (float *)malloc(sizeof(float)*N*TOKENS);
   memset(x,0,sizeof(float)*N*TOKENS);
   x_v = (int16_t *)malloc(sizeof(int16_t)*N*TOKENS);
   memset(x_v,0,sizeof(int16_t)*N*TOKENS);
   x_s = (float16_t *)malloc(sizeof(float16_t)*(N*TOKENS)/32);
   memset(x_s,0,sizeof(float16_t)*(N*TOKENS)/32);
   w = (float *)malloc(N*D*sizeof(float));
   memset(w,0,N*D*sizeof(float));
   y = (float16_t *)malloc(sizeof(float16_t)*D*TOKENS);
   memset(y,0,sizeof(float16_t)*D*TOKENS);
   y2 = (float *)malloc(sizeof(float)*D*TOKENS);
   memset(y2,0,sizeof(float)*D*TOKENS);
   y32 = (float *)malloc(sizeof(float)*D*TOKENS);
   memset(y32,0xff,sizeof(float)*D*TOKENS);
   bias = (float *)malloc(sizeof(float)*D);
   memset(bias,0,sizeof(float)*D);

   // Generate random activation
   for(int i=0;i < (N*TOKENS);i++) {
      x[i] = x_lo+x_range*randGen();
   }

   // Generate random weight
   for(int i=0;i < N*D;i++) {
      w[i] = w_lo+w_range*randGen();
   }

   // Generate random bias
   for(int i=0;i < D;i++) {
      bias[i] = bias_lo+bias_range*randGen();
   }

   gguf.quantize(w,N*D,N,D,false,ZUF_QUANT_INT16);

   kernel_ref_llm_quantize_exe(0,N*TOKENS,x,TensorDataTypeFloat32,x_s,x_v);

   kernel_ref_llm_linear_i16_exe(0,TOKENS,N,D,32,x_v,x_s,(int16_t *)gguf.m_qq,gguf.m_qs,y32,bias,2.0f);

   gguf.quantize(w,N*D,N,D,reorder_weights,ZUF_QUANT_INT16);

   FLUSH_DATA_CACHE();

   kernel_llm_quantize_exe(0,N*TOKENS,x,TensorDataTypeFloat32,x_s,x_v);

   kernel_llm_done();

   kernel_llm_linear_i16_exe(0,TOKENS,N,D,32,x_v,x_s,(int16_t *)gguf.m_qq,gguf.m_qs,y2,bias,2.0f);

#if 0
   for(int i=0;i < TOKENS;i++) {
      kernel_llm_linear_i16_exe(0,1,N,D,32,x_v+(N*i),x_s+((N*i)/32),(int16_t *)gguf.m_qq,gguf.m_qs,y2+(D*i),bias,2.0f);

      kernel_llm_done();
   }
#endif

   FLUSH_DATA_CACHE();

   for(int i=0;i < (D*TOKENS);i++) {
      y_expect = y32[i];
      y_got = y2[i];
      if(y_expect==0)
         error = ABS(y_got);
      else
         error = ABS((y_expect-y_got)/y_expect);
      if(!(error <= 0.001f)) {
         TEST_FAIL();
      }
   }
   free(x);
   free(x_v);
   free(x_s);
   free(w);
   free(y);
   free(y2);
   free(y32);
   free(bias);
}

//-----------------
// Verify results between kernel_llm_find_k_max and kernel_ref_llm_find_k_max
//-----------------

void test_llm_k_max() {
   int N=30000;
   int K=40;
   float16_t *x;
   float x_lo=0.1,x_range=2.0;
   float scale=1.0;
   float min;
   int i,j;
   static int top[100];
   static float16_t topp[100];

   x = (float16_t *)malloc(sizeof(float16_t)*N);
   for(int i=0;i < N;i++) {
      x[i] = F2BF(x_lo+x_range*randGen());
   }

   kernel_llm_find_k_max(x,N,K,scale,top,topp);

   kernel_llm_done();

   FLUSH_DATA_CACHE();

   for(int i=0;i < K;i++) {
      if(i==0)
         min = BF2F(topp[i]);
      else
         min = MIN(min,BF2F(topp[i]));
   }

   for(i=0;i < N;i++) {
      for(j=0;j < K;j++) {
         if(top[j]==i)
            break;
      }
      if(j < K)
         continue;
      if(BF2F(x[i]) > min) {
         TEST_FAIL();
      }
   }
   // Make sure it is sorted from hi to lo

   for(i=0;i < K-1;i++) {
      if(topp[i] < topp[i+1]) {
         TEST_FAIL();
      }
   }

   free(x);
}

#define PROJECTION_MAX_ERROR 1e-5f

//-------------------
// Verify results between kernel_llm_projection_exe and kernel_ref_llm_projection_exe
//-------------------

static void test_llm_projection_size(int imageWidth,int imageHeight) {
   assert(imageWidth==imageHeight && (imageWidth==256 || imageWidth==512));
   int image_sz=3*imageWidth*imageHeight;
   int weight_sz=768*768;
   int output_sz=(imageWidth/16)*(imageHeight/16)*768;
   int8_t *image;
   int16_t *weight;
   float *weight_scale,*position;
   float *y_expect,*y_got;
   float diff;

   randInit(1234);

   image = (int8_t *)malloc(image_sz*sizeof(int8_t));
   weight = (int16_t *)malloc(weight_sz*sizeof(int16_t));
   weight_scale = (float *)malloc(768*sizeof(float));
   position = (float *)malloc(output_sz*sizeof(float));
   y_expect = (float *)malloc(output_sz*sizeof(float));
   y_got = (float *)malloc(output_sz*sizeof(float));
   assert(image && weight && weight_scale && position && y_expect && y_got);

   // CHW image and row-major [output][input] weights.
   for(int i=0;i < image_sz;i++) {
      image[i] = (int8_t)(-127.0f+254.0f*randGen());
   }
   // Keep the INT32 dot product within range, as in the vision encoder.
   for(int i=0;i < weight_sz;i++) {
      weight[i] = (int16_t)(-21845.0f+43690.0f*randGen());
   }
   for(int i=0;i < 768;i++) {
      weight_scale[i] = (0.5f+randGen())*1e-7f;
   }
   for(int i=0;i < output_sz;i++) {
      position[i] = randGen();
      y_got[i] = NAN; // Detect output elements the kernel did not write.
   }

   kernel_ref_llm_projection_exe(0,image,y_expect,weight,weight_scale,position,imageWidth,imageHeight);

   FLUSH_DATA_CACHE();

   kernel_llm_projection_exe(0,image,y_got,weight,weight_scale,position,imageWidth,imageHeight);
   kernel_llm_done();
   FLUSH_DATA_CACHE();

   for(int i=0;i < output_sz;i++) {
      diff = fabs(y_expect[i]-y_got[i]);
      if(!(diff <= PROJECTION_MAX_ERROR)) {
         TEST_FAIL();
      }
   }
   free(image);
   free(weight);
   free(weight_scale);
   free(position);
   free(y_expect);
   free(y_got);
}

// Test the configured projection size.
void test_llm_projection() {
//   test_llm_projection_size(256,256);
   test_llm_projection_size(512,512);
}

static void test_pixel_shuffle_size(int imageSize) {
   assert(imageSize==256 || imageSize==512);
   const int grid=imageSize/16;
   float *x;
   float *y_expect;
   float *y_got;
   int sz=grid*grid*768;

   x = (float *)malloc(sz*sizeof(float));

   y_expect = (float *)malloc(sz*sizeof(float));

   y_got = (float *)malloc(sz*sizeof(float));

   assert(x && y_expect && y_got);

   for(int i=0;i < sz;i++) {
      x[i] = randGen();
      y_got[i] = NAN;
   }

   kernel_ref_llm_f32_pixel_shuffle_exe(0,grid,768,4,(const float *)x,y_expect);

   FLUSH_DATA_CACHE();

   kernel_llm_f32_pixel_shuffle_exe(0,grid,768,4,(const float *)x,y_got);

   kernel_llm_done();
   FLUSH_DATA_CACHE();

   for(int i=0;i < sz;i++)
   {
      if(y_expect[i] != y_got[i]) {
         TEST_FAIL();
      }
   }
   free(x);
   free(y_expect);
   free(y_got);
}

void test_pixel_shuffle() {
   test_pixel_shuffle_size(256);
   test_pixel_shuffle_size(512);
}

// -------------------
// Verify LLM kernel functions
//---------------------

void run_llm() {
   test_llm_projection();
   test_llm_i16_linear();
   test_llm_i16_linear();
   test_llm_f32_gelu();
   test_pixel_shuffle();
   test_llm_projection();
   test_llm_linear();
   test_llm_linear();
   test_llm_dot_product();
   test_llm_dot_product2();
   test_llm_sine();
   test_llm_cosine();
   test_llm_rope();
   test_llm_rms();
   test_llm_f32_residual();
   test_llm_residual();
   test_llm_SwiGLU();
   test_llm_softmax();
   test_llm_f32_softmax();
   test_llm_quantize();
   test_llm_matmul_q4();
   test_llm_matmul_q8();
   test_llm_k_max();
}
