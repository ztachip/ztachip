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
#include "apps/resize/resize.h"
#include "apps/resize/kernels/resize.h"
#include "apps/resize/reference/resize_ref.h"

void test_resize_small();

// Test image resize

static void resize(const char *fname_in,int w,int h,int dst_w,int dst_h)
{
   GraphNodeResize graph;
   Graph g;
   TENSOR input,output;
   ZtaStatus rc;

   if(input.CreateWithBitmap(fname_in)!=ZtaStatusOk) TEST_FAIL();

   rc=graph.Create(&input,&output,dst_w,dst_h);
   assert(rc==ZtaStatusOk);
   g.Clear();
   g.Add(&graph);
   rc=g.Verify();
   assert(rc==ZtaStatusOk);
   FLUSH_DATA_CACHE();
   g.Prepare();
   g.RunUntilCompletion();
   FLUSH_DATA_CACHE();
   // Zero filter and SPU arguments rebuild the graph's private box tables.
   std::vector<uint8_t> temp(3*dst_w*h);
   std::vector<uint8_t> ref(3*dst_w*dst_h,0xa5);
   kernel_ref_resize_exe(0,(uintptr_t)input.GetBuf(),(uintptr_t)ref.data(),(uintptr_t)temp.data(),
                         0,0,0,0,0,0,0,3,w,h,dst_w,dst_h,
                         BOX_RESIZE_MAX_OUTBUF*w/dst_w,BOX_RESIZE_MAX_OUTBUF*h/dst_h);
   if(memcmp(ref.data(),output.GetBuf(),dst_w*dst_h*3) != 0) {
      TEST_FAIL();
   }
}

// Test for different image resize

int test_resize() {
   resize("resize.bmp",960,540,800,400);
   resize("resize.bmp",960,540,768,300);
   resize("resize.bmp",960,540,660,256);
   resize("resize.bmp",960,540,560,200);
   resize("resize.bmp",960,540,400,180);
   resize("resize.bmp",960,540,320,172);
   resize("resize.bmp",960,540,248,140);
   return 0;
}

void run_resize() {
   test_resize_small();
   test_resize();
}
