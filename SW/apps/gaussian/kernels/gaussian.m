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

#include "../../../base/ztalib.h"
#include "gaussian.h"
#include "gaussian.p.img"
#include "gaussian.h"

// Planar 7x7 Gaussian blur. Only a tile fits in PCORE registers.
// Split each channel into horizontal bands. Each HART owns its registers
// and yields explicitly so DDR transfers overlap the other HART's local
// computation. Broadcast the same Q10 filter once per HART for all planes.
//
// Each core computes eight columns. Lane K covers four rows starting
// at y*dy + 4*K. A 14x10 input supplies an 8x4 output per lane. The 16
// threads cover rows 0 and 1, then 2 and 3 in iconv::exe_7x7 (gaussian.p).

// Every kernel module must be declared with line below
>DECLARE_MODULE; 

extern void mycallback(int);

typedef struct {
   uint32_t input;
   uint32_t output;
   uint32_t kernel;
   int nchannel;
   int ksz;
   int w;
   int h;
   int src_w;
   int src_h;
   int x_off;
   int y_off;
   int dst_w;
   int dst_h;
} Request;

// CONCURRENT accesses banks in parallel and can reorder via scratch
// SRAM. The bounded MEM transfers pad missing input samples and trim
// the final store to the destination plane.
static void iconv(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h,pad;
   int ch,inputLen;
   uint32_t input,output;
   int x,y,cnt;
   int x_off,y_off;

   x_off=req->x_off;
   y_off=req->y_off;
   pad=(req->ksz/2);
   // On four cores dx2 is 32 columns and dx is 29. Keep the three
   // columns needed on the left, exchange borders between neighbors
   // and recompute the overlap as the next block starts.
   dx2=NUM_PCORE*TILE_DX_DIM;
   dx=NUM_PCORE*TILE_DX_DIM-pad;
   dy=TILE_DY_DIM*VECTOR_WIDTH;
   dxcnt=(req->w+dx-1)/dx;
   dycnt=(req->h+dy-1)/dy;
   h=(req->h+TILE_DY_DIM-1)/TILE_DY_DIM;

   if(pid==0) {
      from=0;
      to=(dycnt<=1)?dycnt:dycnt/2;
   } else {
      if(dycnt <= 1)
         return;
      from=dycnt/2;
      to=dycnt;
   }

   // Initialize window pointers before loading the 49 shared coefficients.
   >DTYPE(INT16)PCORE(NUM_PCORE)[*][:].iconv::init._ksz <= INT16(req->ksz);

   > EXE_LOCKSTEP(iconv::init,NUM_PCORE);
   ztaTaskYield();

   >DTYPE(INT16)PCORE(NUM_PCORE)[*].iconv::k[0:req->ksz-1][0:req->ksz-1] <= DTYPE(INT16)MEM(req->kernel)[0:req->ksz*req->ksz-1];

   for(ch=0;ch < req->nchannel;ch++) {
      inputLen=req->src_w*req->src_h;
      input=req->input+inputLen*ch;
      inputLen-=y_off*req->src_w;
      input+=y_off*req->src_w;
      input-=req->src_w*pad;
      inputLen+=req->src_w*pad;
      output=req->output+ch*(req->dst_w*req->dst_h);
      for(y=from;y < to;y++) {
         for(x=0;x < dxcnt;x++) {
            cnt=NUM_PCORE;
            // Carry the next left border from the previous block's last core.
            if(x>0) {
               >DTYPE(UINT8)PCORE(NUM_PCORE)[0].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
               >DTYPE(UINT8)PCORE(NUM_PCORE)[cnt-1].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];
            } else {
               // Zero the left border of the first block.
               >DTYPE(INT8)PCORE(NUM_PCORE)[0].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT8(0);
            }

            // Load adjacent columns and stack vertical tiles in vector lanes.
            >CONCURRENT DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
            >DTYPE(UINT8)MEM(input,inputLen(h,TILE_DY_DIM+,req->src_w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx+x_off:x*dx+dx2+x_off-1];

            // LATEST waits for writes to the source registers to finish.
            // Fill right borders from the next core's first columns.
            >DTYPE(UINT8)PCORE(NUM_PCORE)[0:cnt-2].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
            >DTYPE(UINT8) LATEST PCORE(NUM_PCORE)[1:cnt-1].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

            // Fill left borders from the preceding core's last columns.
            >DTYPE(UINT8)PCORE(NUM_PCORE)[1:cnt-1].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
            >DTYPE(UINT8)PCORE(NUM_PCORE)[0:cnt-2].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

            if(y==0) {
               >DTYPE(INT8)PCORE(NUM_PCORE)[*].iconv::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT8(0);
            }
            > EXE_LOCKSTEP(iconv::exe_7x7,NUM_PCORE);

            ztaTaskYield();

            // Gather lanes and cores in image row order, bounded by MEM.
            >DTYPE(UINT8)MEM(output,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
            >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(UINT8) PCORE(NUM_PCORE)[II].iconv::outbuf(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];
         }
      }
   }
}

// GraphNodeGaussian supplies ksz = 7 for the fixed 7x7 PCORE worker.

void kernel_gaussian_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _kernel,
   int _nchannel,
   int _ksz,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h
)
{
   Request req;
   
   ztaInitPcore(zta_pcore_img);
   
   req.input=_input;
   req.output=_output;
   req.kernel=_kernel;
   req.nchannel=_nchannel;
   req.ksz=_ksz;
   req.w=_w;
   req.h=_h;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.x_off=_x_off;
   req.y_off=_y_off;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;
   
   ztaDualHartExecute(iconv,&req);

   ztaJobDone(_req_id);
}
