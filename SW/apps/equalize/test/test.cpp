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
#include "apps/equalize/equalize.h"

// Test histogram

#define HISTOGRAM_W        256
#define HISTOGRAM_H        256
#define HISTOGRAM_CHANNEL  3

int test_histogram()
{
   uint8_t *input;
   int src_w, src_h;
   static uint8_t pict_in[HISTOGRAM_W*HISTOGRAM_H*HISTOGRAM_CHANNEL];
   static uint8_t pict_out[HISTOGRAM_W*HISTOGRAM_H*HISTOGRAM_CHANNEL];
   FILE *fp;
   int dst_w,dst_h;
   int nchannels;
   int r,c;
   TENSOR inputTensor,outputTensor;
   ZtaStatus rc;
   Graph graph;
   GraphNodeEqualize graphNode;
   uint8_t *output2;

   nchannels=HISTOGRAM_CHANNEL;

   fp = fopen("histogram_in.bin", "rb");
   assert(fp);
   fread(pict_in, 1, HISTOGRAM_W * HISTOGRAM_H * nchannels, fp);
   fclose(fp);

   fp = fopen("histogram_out.bin", "rb");
   assert(fp);
   fread(pict_out, 1, HISTOGRAM_W * HISTOGRAM_H * nchannels, fp);
   fclose(fp);

   dst_w = HISTOGRAM_W;
   dst_h = HISTOGRAM_H;
   src_w = dst_w;
   src_h = dst_h;

   std::vector<int> inputDim={nchannels,src_h,src_w};
   inputTensor.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,inputDim);
   input=(uint8_t *)inputTensor.GetBuf();
   memcpy(input,pict_in,inputTensor.GetBufLen());

   rc=graphNode.Create(&inputTensor,&outputTensor);
   assert(rc==ZtaStatusOk);
   graph.Add(&graphNode);
   rc=graph.Verify();
   assert(rc==ZtaStatusOk);
   FLUSH_DATA_CACHE();
   graph.Prepare();
   graph.RunUntilCompletion();
   FLUSH_DATA_CACHE();
   graph.Prepare();
   graph.RunUntilCompletion();
   FLUSH_DATA_CACHE();

   output2=(uint8_t *)outputTensor.GetBuf();

   for (r = 0; r < (nchannels*dst_h); r++) {
      for (c = 0; c < dst_w; c++) {
         if (output2[r*dst_w + c] != pict_out[r*dst_w + c]) {
            if (ABS(output2[r*dst_w + c] - pict_out[r*dst_w + c]) >= 10) {
               TEST_FAIL();
            }
         }
      }
   }
   return 0;
}

void run_equalize() {
   test_histogram();
}
