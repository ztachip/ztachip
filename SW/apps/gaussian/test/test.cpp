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
#include "apps/gaussian/gaussian.h"
#include "apps/gaussian/reference/gaussian_ref.h"

// Test gaussian blurring

int test_gaussian() {
   FILE *fp;
   int i;
   int ch,w,h,dst_w,dst_h;
   int src_w,src_h;
   char fname[100];
   uint8_t *input,*output,*p;
   int x_off=0;
   int y_off=0;
   TENSOR inputTensor,outputTensor;
   GraphNodeGaussian graphNode;
   ZtaStatus rc;
   Graph graph;

   for(x_off=0;x_off <= 0;x_off++) {
      y_off=x_off;
      for(w=200;w <= 200;w++) {
         h=w;
         src_w=w+2*x_off;
         src_h=h+2*y_off;
         dst_w=w;
         dst_h=h;

         std::vector<int> dim={3,src_h,src_w};
         inputTensor.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,dim);
         input=(uint8_t *)inputTensor.GetBuf();

         // Read input image...
         sprintf(fname,"gaussian_%d_in.bin",w);
         fp=fopen(fname,"rb");
         assert(fp);
         memset(input,0,src_w*src_h*3);

         for(ch=0;ch<3;ch++) {
            p=input+src_w*src_h*ch+(src_w*y_off)+x_off;
            for(i=0;i < h;i++) {
               fread(p,1,w,fp);
               p+=src_w;
            }
         }
         fclose(fp);

         graphNode.Create(&inputTensor,&outputTensor);

         graph.Clear();
         graph.Add(&graphNode);
         rc=graph.Verify();
         assert(rc==ZtaStatusOk);
         FLUSH_DATA_CACHE();
         graph.Prepare();
         graph.RunUntilCompletion();
         FLUSH_DATA_CACHE();

         output=(uint8_t *)outputTensor.GetBuf();

         // Reproduce GraphNodeGaussian::BuildKernel using the node's current sigma.
         const int ksz=7;
         float sigma=graphNode.GetSigma();
         std::vector<int16_t> kernel(ksz*ksz);
         for(int y=0;y < ksz;y++) {
            for(int x=0;x < ksz;x++) {
               int dx=x-ksz/2,dy=y-ksz/2;
               float weight=exp(-(dx*dx+dy*dy)/(2*sigma*sigma))/(2*3.14159265*sigma*sigma);
               kernel[y*ksz+x]=(int16_t)(weight*1024);
            }
         }
         std::vector<uint8_t> ref(dst_w*dst_h*3,0xa5);
         kernel_ref_gaussian_exe(0,(uintptr_t)input,(uintptr_t)ref.data(),(uintptr_t)kernel.data(),
                                 3,ksz,w,h,src_w,src_h,x_off,y_off,dst_w,dst_h);
         if(memcmp(ref.data(),output,dst_w*dst_h*3) != 0) {
            TEST_FAIL();
         }
      }
   }
   return 0;
}

void run_gaussian() {
   test_gaussian();
}
