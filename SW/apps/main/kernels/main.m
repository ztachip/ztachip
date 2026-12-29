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
#include "../../../base/ztalib.h"

// Every kernel module must be declared with line below
>DECLARE_MODULE; 

static uint16_t *last_image __attribute__((section(".tcm_data")))=0;

// Program loading is included in each cold kernel timing. No separate board
// time was recorded. YOLO frequently switches between color, convolution
// and routing programs. Keep this issue sequence in TCM so fetching code
// from DDR cannot compete with reading the PCORE image. An unchanged
// program can stay resident, but a switch must drain the previous work.

__attribute__((section(".tcm_text"))) void ztaInitPcore(uint16_t *_image) {
   uint16_t *c_p,*pcore_p;
   int c_len,pcoreLen;
   
   if(last_image==_image)
      return;
   last_image=_image;
   
   pcore_p = _image;
   pcoreLen= pcore_p[0];
   pcore_p++;
   
   c_p = pcore_p+pcoreLen/sizeof(uint16_t);
   c_len = c_p[0];
   c_p++;
   
   c_len=c_len>>1;
   pcoreLen=pcoreLen>>2;
  
   // Keep the drain before a program change. Issue the longer program
   // read first so it overlaps setup of the two constant transfers.
   ZTAM_GREG(0,REG_DP_RUN,0)=DP_OPCODE_NULL+(DP_CONDITION_DP_DONE<<3);
   > PROG((pcoreLen>>1)) <= DTYPE(INT16)MEM((uint32_t)pcore_p,(pcoreLen>>1),4)[:][:];

   // Each VM has its own constants. Restore VM0 before the final barrier.
   c_len=((c_len+3)>>2)<<2;
   ZTAM_GREG(0,REG_DP_VM_TOGGLE,0)=0;
   if(c_len > 0) {
      > DTYPE(INT16) PCORE[*].root.constant[0:c_len-1] <= DTYPE(INT16)MEM((uint32_t)c_p,c_len/4,4)[0:c_len/4-1][:];
   }
   ZTAM_GREG(0,REG_DP_VM_TOGGLE,0)=0;

   // Set pcore process0's constant memory space.
   // Tranfer must be done in 64bit transaction

   if(c_len > 0) {
      > DTYPE(INT16) PCORE[*].root.constant[0:c_len-1] <= DTYPE(INT16)MEM((uint32_t)c_p,c_len/4,4)[0:c_len/4-1][:];
   }

   > BARRIER;
}

// Download code to stream processor
// Code for stream processor is a table lookup to map between input and output

__attribute__((section(".tcm_text"))) void ztaInitStream(uint32_t _spu) {
   int spuCnt;
   if(_spu ) {
      spuCnt=*((uint16_t *)_spu);
      _spu += sizeof(uint16_t);
      > SPU <= DTYPE(INT16)MEM(_spu,spuCnt*SPU_LOOKUP_SIZE)[:];
      > BARRIER;
   }
}

// A job is finished

void ztaJobDone(unsigned int job_id) {
   >CALLBACK(0,job_id);
}
