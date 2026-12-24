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

#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include "src/soc.h"
#include "base/zta.h"
#include "base/util.h"
#include "tests/test.h"
#include "apps/canny/canny.h"
#include "apps/canny/kernels/canny.h"
#include "apps/canny/reference/canny_ref.h"

// Test edge detection

int test_canny()
{
   char fname[200];
   FILE *fp;
   int w,h;
   int i;
   int src_w,src_h;
   int x_off,y_off;
   uint8_t *input,*output;
   uint8_t *p;
   GraphNodeCanny graphNode;
   TENSOR inputTensor,outputTensor;
   ZtaStatus rc;
   Graph graph;

   w=200;
   h=200;

   for(x_off=0,y_off=0;x_off <= 0;x_off++,y_off++) {
      src_w=w+2*x_off;
      src_h=h+2*y_off;

      // Read input image...
      sprintf(fname,"canny_%d_in.bin",w);
      fp=fopen(fname,"rb");
      assert(fp);

      std::vector<int> input_dim={1,src_w,src_h};
      inputTensor.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeMonochromeSingleChannel,input_dim);
      input=(uint8_t *)inputTensor.GetBuf();

      memset(input,0,src_w*src_h);
      p=input+(src_w*y_off)+x_off;
      for(i=0;i < h;i++) {
         fread(p,1,w,fp);
         p+=src_w;
      }
      fclose(fp);

      rc=graphNode.Create(&inputTensor,&outputTensor);
      assert(rc==ZtaStatusOk);

      graph.Clear();
      graph.Add(&graphNode);
      rc=graph.Verify();
      assert(rc==ZtaStatusOk);
      FLUSH_DATA_CACHE();
      graph.Prepare();
      graph.RunUntilCompletion();
      FLUSH_DATA_CACHE();

      output=(uint8_t *)outputTensor.GetBuf();

      int lo,hi;
      graphNode.GetThreshold(&lo,&hi);
      std::vector<int16_t> magnitude(w*h),maxima(w*h);
      std::vector<uint8_t> phase(w*h);
      std::vector<uint8_t> ref(w*h,0xa5);
      kernel_ref_canny_exe(0,(uintptr_t)input,(uintptr_t)magnitude.data(),
                           (uintptr_t)phase.data(),(uintptr_t)maxima.data(),
                           (uintptr_t)ref.data(),lo,hi,w,h,src_w,src_h,x_off,y_off,w,h);
      if(memcmp(ref.data(),output,w*h) != 0) {
         TEST_FAIL();
      }
   }
   return 0;
}

void run_canny() {
   test_canny();
}
