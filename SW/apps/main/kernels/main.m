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

// Shared kernel setup and completion. A PCORE program, the PCORE stream
// tables and the FPU lane maps are three different pieces of state.
// Reusing a program does not establish which maps are resident. Upload
// the required maps on entry before either HART issues its first consumer.
//
// For FPU maps, build the ordinary ztaBuildSpuBundle layout. HART 0 reads
// the count, stages the payload in an unused word-aligned SCRATCH range
// and issues PROGRAM_SPU. One map is 128 pairs of signed 16-bit slope and
// intercept, or 512 bytes. One upload fills both lanes. Hardware waits for
// earlier results to drain. The barrier also prevents a caller from reusing
// the staging area too early. A yield has no such ordering guarantee.
//
// Only the caller that owns the job issues ztaJobDone. A helper finishing
// its local work does not imply that the other HART has drained its writes.

#include <assert.h>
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

// Called on HART 0 before either HART uses the new curves. SCRATCH is
// private per job. The caller lends a word-aligned, dead tile until the
// barrier. Reuse ztaBuildSpuBundle verbatim, skipping only its count.
// Each scalar X read broadcasts slope (low) and intercept (high) to both
// lanes. The DP waits for the upload, then the barrier covers both VMs.
void ztaInitFpuStream(const int16_t *bundle,uint32_t stage) {
   const int maps=bundle[0];
   assert(maps>=1 && maps<=4 && !(stage&3));
   assert(stage<=SRAM_SIZE-maps*SPU_LOOKUP_SIZE*sizeof(int16_t));
   const int words=maps*SPU_LOOKUP_SIZE;
   uint32_t src=(uint32_t)(bundle+1);
   > DTYPE(INT16)SCRATCH(stage,words)[:] <= DTYPE(INT16)MEM(src,words)[:];
   > FPU.PROGRAM_SPU(src=stage,maps=maps);
   > BARRIER;
}

// A job is finished

void ztaJobDone(unsigned int job_id) {
   >CALLBACK(0,job_id);
}
