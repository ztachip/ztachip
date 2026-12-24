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
#include "apps/of/of.h"
#include "apps/of/kernels/of.h"
#include "apps/of/reference/of_ref.h"

// Test optical flow

int test_of() {
   char fname[200];
   FILE *fp;
   int w,h;
   int i,j;
   int src_w,src_h;
   TENSOR input[2];
   TENSOR inputCurr;
   TENSOR x_gradient;
   TENSOR y_gradient;
   TENSOR t_gradient;
   TENSOR x_vect;
   TENSOR y_vect;
   TENSOR display;
   uint8_t *input_p[2];
   int16_t *x_gradient_p;
   int16_t *y_gradient_p;
   int16_t *t_gradient_p;
   int16_t *x_vect_p;
   int16_t *y_vect_p;
   uint8_t *display_p;
   uint8_t *p;
   GraphNodeOpticalFlow graphNode;
   Graph graph;
   ZtaStatus rc;

   w=640;
   h=480;
   src_w=w;
   src_h=h;

   // Load the 2 images

   std::vector<int> dim={1,src_h,src_w};
   input[0].Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeMonochromeSingleChannel,dim);
   input[1].Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeMonochromeSingleChannel,dim);
   inputCurr.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeMonochromeSingleChannel,dim);
   input_p[0]=(uint8_t *)input[0].GetBuf();
   input_p[1]=(uint8_t *)input[1].GetBuf();

   for(j=0;j < 2;j++) {
      sprintf(fname,"optical_flow_%d_in.bin",j+1);
      fp=fopen(fname,"rb");
      assert(fp);
      memset(input_p[j],0,src_w*src_h);
      p=input_p[j];
      for(i=0;i < h;i++) {
         fread(p,1,w,fp);
         p+=src_w;
      }
      fclose(fp);
   }

   rc=graphNode.Create(&inputCurr,&x_gradient,&y_gradient,&t_gradient,&x_vect,&y_vect,&display);
   assert(rc==ZtaStatusOk);
   graph.Clear();
   graph.Add(&graphNode);
   rc=graph.Verify();
   assert(rc==ZtaStatusOk);

   memcpy(inputCurr.GetBuf(),input[1].GetBuf(),inputCurr.GetBufLen());
   FLUSH_DATA_CACHE();
   graph.Prepare();
   graph.RunUntilCompletion();
   FLUSH_DATA_CACHE();

   memcpy(inputCurr.GetBuf(),input[0].GetBuf(),inputCurr.GetBufLen());
   FLUSH_DATA_CACHE();
   graph.Prepare();
   graph.RunUntilCompletion();
   FLUSH_DATA_CACHE();

   x_gradient_p=(int16_t *)x_gradient.GetBuf();
   y_gradient_p=(int16_t *)y_gradient.GetBuf();
   t_gradient_p=(int16_t *)t_gradient.GetBuf();
   x_vect_p=(int16_t *)x_vect.GetBuf();
   y_vect_p=(int16_t *)y_vect.GetBuf();
   display_p=(uint8_t *)display.GetBuf();

   // Verify magnitude vector
   int x_mag,y_mag;
   int v;
   uint8_t rgb[3];
   for(int r=0;r<src_h;r++) {
     for(int c=0;c < src_w;c++) {
        x_mag=x_vect_p[r*src_w+c];
        y_mag=y_vect_p[r*src_w+c];
        rgb[0]=display_p[r*src_w+c];
        rgb[1]=display_p[r*src_w+c+src_w*src_h];
        rgb[2]=display_p[r*src_w+c+2*src_w*src_h];
        if(x_mag > 0)
           v=x_mag;
        else
           v=0;
        if(v>255)
           v=255;
        if(v != rgb[0]) {
           TEST_FAIL();
        }
        if(x_mag < 0)
           v=-x_mag;
        else
           v=0;
        if(v>255)
           v=255;
        if(v != rgb[1]) {
           TEST_FAIL();
        }
        if(y_mag < 0)
           v=-y_mag;
        else
           v=y_mag;
        if(v>255)
           v=255;
        if(v != rgb[2]) {
           TEST_FAIL();
        }
     }
   }

   // The second run uses frame 0 as current and frame 1 as previous.
   uintptr_t frames[2]={(uintptr_t)input_p[0],(uintptr_t)input_p[1]};
   std::vector<int16_t> gx(w*h),gy(w*h),gt(w*h),vx(w*h),vy(w*h);
   size_t bytes=w*h*sizeof(int16_t);
   std::vector<uint8_t> ref(3*w*h,0xa5);
   kernel_ref_of_exe(0,frames,(uintptr_t)gx.data(),(uintptr_t)gy.data(),(uintptr_t)gt.data(),
                     (uintptr_t)vx.data(),(uintptr_t)vy.data(),(uintptr_t)ref.data(),0,
                     w,h,src_w,src_h,0,0,w,h);
   if(memcmp(gx.data(),x_gradient_p,bytes) || memcmp(gy.data(),y_gradient_p,bytes) ||
      memcmp(gt.data(),t_gradient_p,bytes) || memcmp(vx.data(),x_vect_p,bytes) ||
      memcmp(vy.data(),y_vect_p,bytes) || memcmp(ref.data(),display_p,3*w*h)) {
      TEST_FAIL();
   }
   return 0;
}

void run_of() {
   test_of();
}
