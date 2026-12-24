//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except INBUF compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to INBUF writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include "base/ztalib.h"
#include "src/soc.h"
#include "test_dma.p.img"
#include "tests/test.h"
#include "../reference/dma_ref.h"

// Every kernel module must be declared with line below
>DECLARE_MODULE;

int8_t INBUF[2*1024+256];

int8_t OUTBUF[2*1024+256];

static int SEED=0;

// ---------------
// Suite of tests to test various memory transfer scenario in different vector
// width
//-----------------

typedef struct {
   uint32_t in_p;
   uint32_t out_p;
   int len;
} REQUEST;

//------------------------------
// Test DDR<->PCORE transfers of INT8 data in vector mode
//------------------------------

#if 1
static void dma_1_1(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      >DTYPE(INT8)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_1::x[:] <= DTYPE(INT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_1::exe,NUM_PCORE);

      ztaTaskYield();

      >DTYPE(INT8)MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1] <= DTYPE(INT8)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_1::y[:];
   }
   >BARRIER;
}

//------------------------------
// Test DDR<->PCORE transfers of INT8 data in scalar mode
//------------------------------

static void dma_1_2(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > DTYPE(INT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::x[K]
      > <=
      > DTYPE(INT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_1::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(INT8) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      > DTYPE(INT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::y[K];
   }
   >BARRIER;
}

//------------------------------
// Test DDR<->PCORE transfers of INT8 data in scatter mode
//------------------------------

static void dma_1_3(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > SCATTER DTYPE(INT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::x[K]
      > <=
      > DTYPE(INT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_1::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(INT8) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      > SCATTER DTYPE(INT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::y[K];
   }
   >BARRIER;
}

static int16_t spuEval(int16_t _in,void *pparm,uint32_t parm,uint32_t parm2) {
    return _in+2;
}

void test_dma_1(int testcase,int OFFSET) {
   REQUEST req;
   int i;
   int8_t *inbuf;
   int8_t *outbuf;
   int sz;
   static ZTA_SHARED_MEM stream=0;

   if(stream==0)
      stream=ztaBuildSpuBundle(1,spuEval,0,0,0);

   ztaInitPcore(zta_pcore_img);
   ztaInitStream((uintptr_t)stream);

   sz=1024;

   inbuf = &INBUF[OFFSET];
   outbuf = &OUTBUF[OFFSET];

   req.in_p=(uint32_t)inbuf;
   req.out_p=(uint32_t)outbuf;
   req.len = sz;

   for(i=0;i < req.len;i++)
      inbuf[i]=(int8_t)(i&0x3F)+SEED;

   FLUSH_DATA_CACHE();
   if(testcase==1)
      ztaDualHartExecute(dma_1_1,&req);
   else if(testcase==2)
      ztaDualHartExecute(dma_1_2,&req);
   else if(testcase==3)
      ztaDualHartExecute(dma_1_3,&req);
   else
   {
      assert(0);
   }

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < req.len;i++) {
      if(outbuf[i] != dma_ref_byte(i, SEED, 1)) {
         test_fail(i, dma_ref_byte(i, SEED, 1), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}
#endif

//------------------------------
// Test DDR<->PCORE transfers of UINT8 data in vector mode
//------------------------------

#if 1
static void dma_2_1(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      >DTYPE(UINT8)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_2::x[:] <= DTYPE(UINT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_2::exe,NUM_PCORE);

      ztaTaskYield();

      >DTYPE(UINT8)MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1] <= DTYPE(UINT8)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_2::y[:];
   }
}

static void dma_2_2(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(J=0:NUM_THREAD_PER_CORE-1) FOR(I=0:NUM_PCORE-1) PCORE(NUM_PCORE)[I].THREAD[J].test_dma_1::x[K]
      > <=
      > DTYPE(UINT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_2::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(UINT8) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      >  DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(J=0:NUM_THREAD_PER_CORE-1) FOR(I=0:NUM_PCORE-1) PCORE(NUM_PCORE)[I].THREAD[J].test_dma_1::y[K];
   }
   >BARRIER;
}

//------------------------------
// Test DDR<->PCORE transfers of UINT8 data in scatter mode
//------------------------------

static void dma_2_3(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > SCATTER DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::x[K]
      > <=
      > DTYPE(UINT8)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_1::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(UINT8) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      > SCATTER DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:1) FOR(I=0:NUM_PCORE-1) FOR(J=0:7) PCORE(NUM_PCORE)[I].THREAD(2,8)[JJ][J].test_dma_1::y[K];
   }
   >BARRIER;
}

void test_dma_2(int testcase,int OFFSET) {
   REQUEST req;
   int i;
   int8_t *inbuf;
   int8_t *outbuf;
   int sz;

   ztaInitPcore(zta_pcore_img);

   sz=1024;

   inbuf = &INBUF[OFFSET];
   outbuf = &OUTBUF[OFFSET];

   req.in_p=(uint32_t)inbuf;
   req.out_p=(uint32_t)outbuf;
   req.len = sz;

   for(i=0;i < req.len;i++)
      inbuf[i]=(int8_t)(i&0x3F)+SEED;

   FLUSH_DATA_CACHE();

   if(testcase==1)
      ztaDualHartExecute(dma_2_1,&req);
   else if(testcase==2)
      ztaDualHartExecute(dma_2_2,&req);
   else if(testcase==3)
      ztaDualHartExecute(dma_2_3,&req);
   else
   {
      assert(0);
   }

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < req.len;i++) {
      if(outbuf[i] != dma_ref_byte(i, SEED, 1)) {
         test_fail(i, dma_ref_byte(i, SEED, 1), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}
#endif

//------------------------------
// Test DDR<->PCORE transfers of UINT8 data in vector mode
//------------------------------

#if 1
static void dma_3_1(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      >DTYPE(INT16)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_3::x[:] <= DTYPE(INT16)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_3::exe,NUM_PCORE);

      ztaTaskYield();

      >DTYPE(INT16)MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1] <= DTYPE(INT16)PCORE(NUM_PCORE)[0:NUM_PCORE-1].THREAD[:].test_dma_3::y[:];
   }
}

static void dma_3_2(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > DTYPE(INT16) FOR(K=0:VECTOR_WIDTH-1) FOR(J=0:NUM_THREAD_PER_CORE-1) FOR(I=0:NUM_PCORE-1) PCORE(NUM_PCORE)[I].THREAD[J].test_dma_1::x[K]
      > <=
      > DTYPE(INT16)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_2::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(INT16) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      >  DTYPE(INT16) FOR(K=0:VECTOR_WIDTH-1) FOR(J=0:NUM_THREAD_PER_CORE-1) FOR(I=0:NUM_PCORE-1) PCORE(NUM_PCORE)[I].THREAD[J].test_dma_1::y[K];
   }
   >BARRIER;
}

//------------------------------
// Test DDR<->PCORE transfers of UINT8 data in scatter mode
//------------------------------

static void dma_3_3(void *_p,int pid) {
   REQUEST *req=(REQUEST *)_p;
   uint32_t from,to;
   int sz;
   int i;

   if(pid==0) {
      from=0;
      to=req->len/2-1;
   } else {
      from=req->len/2;
      to=req->len-1;
   }
   sz = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;

   for(i=from;i <= to;i += sz) {
      > SCATTER DTYPE(INT16) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:3) FOR(I=0:NUM_PCORE-1) FOR(J=0:3) PCORE(NUM_PCORE)[I].THREAD(4,4)[JJ][J].test_dma_1::x[K]
      > <=
      > DTYPE(INT16)MEM(req->in_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1];

      >EXE_LOCKSTEP(test_dma_1::exe,NUM_PCORE);

      ztaTaskYield();

      > DTYPE(INT16) MEM(req->out_p,(pid==0)?(req->len/2):req->len)[i:i+sz-1]
      > <=
      > SCATTER DTYPE(INT16) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:3) FOR(I=0:NUM_PCORE-1) FOR(J=0:3) PCORE(NUM_PCORE)[I].THREAD(4,4)[JJ][J].test_dma_1::y[K];
   }
   >BARRIER;
}

void test_dma_3(int testcase,int OFFSET) {
   REQUEST req;
   int i;
   int16_t *inbuf;
   int16_t *outbuf;
   int sz;

   ztaInitPcore(zta_pcore_img);

   sz=1024;

   inbuf = (int16_t *)&INBUF[OFFSET];
   outbuf = (int16_t *)&OUTBUF[OFFSET];

   req.in_p=(uint32_t)inbuf;
   req.out_p=(uint32_t)outbuf;
   req.len = sz;

   for(i=0;i < req.len;i++)
      inbuf[i]=(int16_t)i+SEED;

   FLUSH_DATA_CACHE();

   if(testcase==1)
      ztaDualHartExecute(dma_3_1,&req);
   else if(testcase==2)
      ztaDualHartExecute(dma_3_2,&req);
   else if(testcase==3)
      ztaDualHartExecute(dma_3_3,&req);
   else
   {
      assert(0);
   }

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < req.len;i++) {
      if(outbuf[i] != dma_ref_word(i, SEED, 1)) {
         test_fail(i, dma_ref_word(i, SEED, 1), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}
#endif
//------------------------------
// Test SCRATCH <->DDR transfers of INT8 data in vector mode
//------------------------------

#if 1
void test_dma_4_1(int sz,int OFFSET) {
   REQUEST req;
   int i;
   int8_t *inbuf;
   int8_t *outbuf;

   ztaInitPcore(zta_pcore_img);

   inbuf = &INBUF[OFFSET];
   outbuf = &OUTBUF[OFFSET];

   for(i=0;i < sz;i++)
      inbuf[i]=(int16_t)(i&0x3f)+SEED;

   FLUSH_DATA_CACHE();

   >DTYPE(INT8)SCRATCH(0)[0:sz-1] <= DTYPE(INT8)MEM((uint32_t)inbuf)[0:sz-1];

   >BARRIER;

   >DTYPE(INT8)MEM((uint32_t)outbuf)[0:sz-1] <= DTYPE(INT8)SCRATCH(0)[0:sz-1];

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < sz;i++) {
      if(outbuf[i] != dma_ref_byte(i, SEED, 0)) {
         test_fail(i, dma_ref_byte(i, SEED, 0), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}

//------------------------------
// Test SCRATCH <->DDR transfers of INT16 data in vector mode
//------------------------------

void test_dma_4_2(int sz,int OFFSET) {
   REQUEST req;
   int i;
   int16_t *inbuf;
   int16_t *outbuf;

   ztaInitPcore(zta_pcore_img);


   inbuf = (int16_t *)&INBUF[OFFSET];
   outbuf = (int16_t *)&OUTBUF[OFFSET];

   for(i=0;i < sz;i++)
      inbuf[i]=(int16_t)i+SEED;

   FLUSH_DATA_CACHE();

   >DTYPE(INT16)SCRATCH(0)[0:sz-1] <= DTYPE(INT16)MEM((uint32_t)inbuf)[0:sz-1];

   >BARRIER;

   >DTYPE(INT16)MEM((uint32_t)outbuf)[0:sz-1] <= DTYPE(INT16)SCRATCH(0)[0:sz-1];

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < sz;i++) {
      if(outbuf[i] != dma_ref_word(i, SEED, 0)) {
         test_fail(i, dma_ref_word(i, SEED, 0), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}


//------------------------------
// Test SCRATCH <->DDR transfers of INT8 data in scalar mode
//------------------------------

void test_dma_4_3(int sz,int OFFSET) {
   REQUEST req;
   int i;
   int8_t *inbuf;
   int8_t *outbuf;

   ztaInitPcore(zta_pcore_img);

   inbuf = &INBUF[OFFSET];
   outbuf = &OUTBUF[OFFSET];

   for(i=0;i < sz;i++)
      inbuf[i]=(int16_t)(i&0x3f)+SEED;

   FLUSH_DATA_CACHE();

   >DTYPE(INT8)SCRATCH(0)[0:sz-1] <= DTYPE(INT8)MEM((uint32_t)inbuf,sz,1)[0:sz-1][0];

   >BARRIER;

   >DTYPE(INT8)MEM((uint32_t)outbuf,sz,1)[0:sz-1][0] <= DTYPE(INT8)SCRATCH(0)[0:sz-1];

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < sz;i++) {
      if(outbuf[i] != dma_ref_byte(i, SEED, 0)) {
         test_fail(i, dma_ref_byte(i, SEED, 0), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}

//------------------------------
// Test SCRATCH <->DDR transfers of INT16 data in scalar mode
//------------------------------

void test_dma_4_4(int sz,int OFFSET) {
   REQUEST req;
   int i;
   int16_t *inbuf;
   int16_t *outbuf;

   ztaInitPcore(zta_pcore_img);


   inbuf = (int16_t *)&INBUF[OFFSET];
   outbuf = (int16_t *)&OUTBUF[OFFSET];

   for(i=0;i < sz;i++)
      inbuf[i]=(int16_t)i+SEED;

   FLUSH_DATA_CACHE();

   >DTYPE(INT16)SCRATCH(0)[0:sz-1] <= DTYPE(INT16)MEM((uint32_t)inbuf,sz,1)[0:sz-1][0];

   >BARRIER;

   >DTYPE(INT16)MEM((uint32_t)outbuf,sz,1)[0:sz-1][0] <= DTYPE(INT16)SCRATCH(0)[0:sz-1];

   ztaJobDone(ztaGetNextJobId(0));
   while(!ztaIsJobQueueDone(0));

   FLUSH_DATA_CACHE();
   for(i=0;i < sz;i++) {
      if(outbuf[i] != dma_ref_word(i, SEED, 0)) {
         test_fail(i, dma_ref_word(i, SEED, 0), outbuf[i]);
      }
   }
   SEED = (SEED+1)%4;
}
#endif

// -----------------
// This test covers most memory transfer scenarios between PCORE,SCRACH and DDR
//-------------------
