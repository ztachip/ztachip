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


extern "C" {
void test_dma_1(int testcase, int offset);
void test_dma_2(int testcase, int offset);
void test_dma_3(int testcase, int offset);
void test_dma_4_1(int size, int offset);
void test_dma_4_2(int size, int offset);
void test_dma_4_3(int size, int offset);
void test_dma_4_4(int size, int offset);
}

void run_dma()
{

   static int sz=8;
   static int OFFSET1=0;
   static int OFFSET2=0;

   for(int i=0;i < 1000;i++) {
#if 1
   // Test memory transfer between PCORE and DDR

   test_dma_1(1,OFFSET1); // DDR<->PCORE/UINT8/VECTOR with UINT8 data format
   test_dma_1(2,OFFSET1); // DDR<->PCORE/UINT8/SCALAR
   test_dma_1(3,OFFSET1); // DDR<->PCORE/UINT8/SCATTER
#endif
#if 1
   // Test memory transfer between PCORE and DDR with INT8 data format

   test_dma_2(1,OFFSET1); // DDR<->PCORE/INT8/VECTOR
   test_dma_2(2,OFFSET1); // DDR<->PCORE/INT8/SCALAR
   test_dma_2(3,OFFSET1); // DDR<->PCORE/INT8/SCATTER
#endif
#if 1
   // Test memory transfer between PCORE and DDR with INT16 data format

   test_dma_3(1,OFFSET2); // DDR<->PCORE/INT16/VECTOR
   test_dma_3(2,OFFSET2); // DDR<->PCORE/INT16/SCALAR
   test_dma_3(3,OFFSET2); // DDR<->PCORE/INT16/SCALAR
#endif
#if 1
   // Test memory transfer between DDR and SCRATCH

   test_dma_4_1(sz,OFFSET1); // DDR<->SCRATCH/INT8/VECTOR
   test_dma_4_2(sz,OFFSET2); // DDR<->SCRATCH/INT16/VECTOR
   test_dma_4_3(sz,OFFSET1); // DDR<->SCRATCH/INT8/SCALAR
   test_dma_4_4(sz,OFFSET2); // DDR<->SCRATCH/INT16/SCALAR
#endif
   // Try different DMA transfer size
   sz++;
   if(sz > 1024)
      sz=8;

   // Try different memory address alignment for INT16 transfer
   OFFSET2 += 2;
   if(OFFSET2 >= 64)
      OFFSET2 = 0;

   // Try different memory address alignment for INT8 transfer
   OFFSET1 += 1;
   if(OFFSET1 >= 64)
      OFFSET1 = 0;


   }
}
