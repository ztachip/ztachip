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

#include <stdbool.h>
#include "../../../base/ztalib.h"
#include "of.h"
#include "of.p.img"

// Every kernel module must be declared with line below
>DECLARE_MODULE; 

// Dense Lucas-Kanade optical flow. See of.p for the fixed-point steps.
//
// To fit a frame in limited PCORE storage, process it in tiles. Each
// HART takes a band of tile rows and has its own PCORE registers. Calls
// to ztaTaskYield() let one HART move data between DDR and registers
// while the other computes entirely from local registers.
//
// Each core covers four columns. Lane K handles a separate 4x4 tile
// starting K*4 rows down the band. Thread tid owns column tid%4 and row
// tid/4 in that tile. CONCURRENT accesses register banks in parallel,
// using scratch SRAM when the transfer needs reordering.
// The MEM extents pad short reads and bound stores to the destination.

extern void mycallback(int);

typedef struct {
   uint32_t input[2];
   uint32_t x_gradient;
   uint32_t y_gradient;
   uint32_t t_gradient;
   uint32_t x_vect;
   uint32_t y_vect;
   uint32_t display;
   uint32_t spu;
   int w;
   int h;
   int src_w;
   int src_h;
   int x_off;
   int y_off;
   int dst_w;
   int dst_h;
} Request;

// Pass 0. Read matching 6x6 tiles from the current and previous frames.
// One traversal produces three signed gradient planes in DDR. Each 4x4
// output tile needs one border pixel on each side for the 3x3 filters.

static void of_phase_0(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h,pad;
   int inputLen;
   uint32_t input[2],x_gradient,y_gradient,t_gradient;
   int x,y,cnt;
   int x_off,y_off;
   int ksz=3;

   x_off=req->x_off;
   y_off=req->y_off;
   pad=(ksz/2);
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

   // Initialize the two window pointers and the shared Sobel coefficients.
   > EXE_LOCKSTEP(of::init,NUM_PCORE);
   ztaTaskYield();

   inputLen=req->src_w*req->src_h;
   input[0]=req->input[0];
   input[1]=req->input[1];
   inputLen-=y_off*req->src_w;
   input[0]+=y_off*req->src_w;
   input[0]-=req->src_w*pad;
   input[1]+=y_off*req->src_w;
   input[1]-=req->src_w*pad;

   inputLen+=req->src_w*pad;
   x_gradient=req->x_gradient;
   y_gradient=req->y_gradient;
   t_gradient=req->t_gradient;

   for(y=from;y < to;y++) {
      for(x=0;x < dxcnt;x++) {
         cnt=NUM_PCORE;
         // Carry the next left border from the previous block's last core.
         if(x>0) {
            >DTYPE(UINT8)PCORE(NUM_PCORE)[0].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(UINT8)PCORE(NUM_PCORE)[cnt-1].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];

            >DTYPE(UINT8)PCORE(NUM_PCORE)[0].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[cnt-1].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];
         } else {
            // Zero the left border of the first block.
            >DTYPE(INT8)PCORE(NUM_PCORE)[0].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT8(0);
            >DTYPE(INT8)PCORE(NUM_PCORE)[0].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT8(0);
         }
         
         >BARRIER;
         
         // Load adjacent columns and stack vertical tiles in vector lanes.

         >CONCURRENT DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(UINT8)MEM(input[0],inputLen(h,TILE_DY_DIM+,req->src_w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx+x_off:x*dx+dx2+x_off-1];

         >CONCURRENT DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(UINT8)MEM(input[1],inputLen(h,TILE_DY_DIM+,req->src_w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx+x_off:x*dx+dx2+x_off-1];

         // LATEST waits for writes to the source registers before reuse.
         // Fill right borders from the next core's first columns.
         >DTYPE(UINT8)PCORE(NUM_PCORE)[0:cnt-2].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[1:cnt-1].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];
         
         // Fill left borders from the preceding core's last columns.

         >DTYPE(UINT8)PCORE(NUM_PCORE)[1:cnt-1].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[0:cnt-2].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

         // Fill right borders from the next core's first columns.
         >DTYPE(UINT8)PCORE(NUM_PCORE)[0:cnt-2].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[1:cnt-1].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
         >DTYPE(UINT8)PCORE(NUM_PCORE)[1:cnt-1].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[0:cnt-2].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

         >BARRIER;
         if(y==0)
         {
            >DTYPE(INT8)PCORE(NUM_PCORE)[*].of::inbuf1(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT8(0);
            >DTYPE(INT8)PCORE(NUM_PCORE)[*].of::inbuf2(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT8(0);
         }

         > EXE_LOCKSTEP(of::calc_gradient,NUM_PCORE);

         ztaTaskYield();

         // Gather lanes and cores in image row order, bounded by MEM.
         >DTYPE(INT16)MEM(x_gradient,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].of::x_gradient(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];

         >DTYPE(INT16)MEM(y_gradient,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].of::y_gradient(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];

         >DTYPE(INT16)MEM(t_gradient,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].of::t_gradient(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];
      }
   }
}

// Pass 1. A 5x5 window needs an 8x8 gradient tile for 4x4 outputs.
// For both passes, load dx2 columns, exchange borders locally and step
// by dx2-pad. The overlap grows from one column to two in this pass.
// Each gradient plane is read with pitch w.

static void of_phase_1(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h2,pad;
   int x_gradientLen;
   uint32_t x_gradient;
   int y_gradientLen;
   uint32_t y_gradient;
   int t_gradientLen;
   uint32_t t_gradient;
   int x,y,cnt;
   int w,h;
   int ksz=OF1_TILE_MAX_KZ;

   pad=(ksz/2);
   w=req->w;
   h=req->h;
   dx2=NUM_PCORE*OF1_TILE_DX_DIM;
   dx=NUM_PCORE*OF1_TILE_DX_DIM-pad;
   dy=OF1_TILE_DY_DIM*VECTOR_WIDTH;
   dxcnt=(w+dx-1)/dx;
   dycnt=(h+dy-1)/dy;
   h2=(h+OF1_TILE_DY_DIM-1)/OF1_TILE_DY_DIM;
   if(pid==0) {
      from=0;
      to=(dycnt<=1)?dycnt:dycnt/2;
   } else {
      if(dycnt <= 1)
         return;
      from=dycnt/2;
      to=dycnt;
   }
   // Set up the input windows and the result slots within the same buffers.
   > EXE_LOCKSTEP(of1::init,NUM_PCORE);
   ztaTaskYield();

   x_gradientLen=w*h*sizeof(int16_t);
   x_gradient=req->x_gradient;
   x_gradient-=w*pad*sizeof(int16_t);
   x_gradientLen+=w*pad*sizeof(int16_t);

   y_gradientLen=w*h*sizeof(int16_t);
   y_gradient=req->y_gradient;
   y_gradient-=w*pad*sizeof(int16_t);
   y_gradientLen+=w*pad*sizeof(int16_t);

   t_gradientLen=w*h*sizeof(int16_t);
   t_gradient=req->t_gradient;
   t_gradient-=w*pad*sizeof(int16_t);
   t_gradientLen+=w*pad*sizeof(int16_t);

   for(y=from;y < to;y++) {
      for(x=0;x < dxcnt;x++) {
         cnt=NUM_PCORE;

         // Carry the next left border from the previous block's last core.
         if(x>0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(INT16)PCORE(NUM_PCORE)[cnt-1].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM-pad:OF1_TILE_DX_DIM+pad-pad-1][:];
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[cnt-1].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM-pad:OF1_TILE_DX_DIM+pad-pad-1][:];

            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[cnt-1].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM-pad:OF1_TILE_DX_DIM+pad-pad-1][:];
         } else {
            // Zero the left border of the first block.
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT16(0);
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT16(0);
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT16(0);
         }
         >BARRIER;
         // Load adjacent columns and stack vertical tiles in vector lanes.
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+OF1_TILE_DX_DIM-1) DTYPE(INT16) PCORE(NUM_PCORE)[II].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT16)MEM(x_gradient,x_gradientLen(h2,OF1_TILE_DY_DIM+,w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:OF1_TILE_DY_DIM+2*pad-1][x*dx:x*dx+dx2-1];

         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+OF1_TILE_DX_DIM-1) DTYPE(INT16) PCORE(NUM_PCORE)[II].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT16)MEM(y_gradient,y_gradientLen(h2,OF1_TILE_DY_DIM+,w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:OF1_TILE_DY_DIM+2*pad-1][x*dx:x*dx+dx2-1];

         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+OF1_TILE_DX_DIM-1) DTYPE(INT16) PCORE(NUM_PCORE)[II].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT16)MEM(t_gradient,t_gradientLen(h2,OF1_TILE_DY_DIM+,w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:OF1_TILE_DY_DIM+2*pad-1][x*dx:x*dx+dx2-1];

         // Fill right borders from the next core's first columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[0:cnt-2].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM+pad:OF1_TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[1:cnt-1].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[1:cnt-1].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[0:cnt-2].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+pad-1][:];

         // Fill right borders from the next core's first columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[0:cnt-2].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM+pad:OF1_TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[1:cnt-1].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[1:cnt-1].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[0:cnt-2].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+pad-1][:];

         // Fill right borders from the next core's first columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[0:cnt-2].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM+pad:OF1_TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[1:cnt-1].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
	     >DTYPE(INT16)PCORE(NUM_PCORE)[1:cnt-1].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[0:cnt-2].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+pad-1][:];
         
         >BARRIER;
         
         if(y==0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[*].of1::x_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT16(0);
            >DTYPE(INT16)PCORE(NUM_PCORE)[*].of1::y_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT16(0);
            >DTYPE(INT16)PCORE(NUM_PCORE)[*].of1::t_gradient(OF1_TILE_DY_DIM+2*pad,OF1_TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT16(0);
         }
         > EXE_LOCKSTEP(of1::calc_lucus_kanade,NUM_PCORE);

         ztaTaskYield();

         // The determinant occupies columns 4..7 of t_gradient. Replace it
         // in place with the SPU reciprocal. This avoids both a division on
         // PCORE and a round trip through DDR between the two of1 workers.
         >DTYPE(INT16)PCORE(NUM_PCORE)[:].of1::t_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1][:]  <= 
         >REMAP(0) DTYPE(INT16)PCORE(NUM_PCORE)[:].of1::t_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[:][OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1][:];

         > EXE_LOCKSTEP(of1::calc_lucus_kanade_final,NUM_PCORE);

         ztaTaskYield();

         >BARRIER;

         // Gather lanes and cores in image row order, bounded by MEM.
         >DTYPE(INT16)MEM(req->x_vect,h,w)[y*dy:y*dy+OF1_TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <= 
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].of1::x_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[I][J][K];

         >DTYPE(INT16)MEM(req->y_vect,h,w)[y*dy:y*dy+OF1_TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <= 
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].of1::y_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[I][J][K];
    
         if(req->display) {
            // With the graph's SPU bundle, red shows the positive part of X.
            >DTYPE(UINT8)MEM(req->display,3,h,w)[0][y*dy:y*dy+OF1_TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <= 
            >REMAP(1) DTYPE(UINT8)CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].of1::x_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[I][J][K]; 

            // Green shows the magnitude of the negative part of X.
            >DTYPE(UINT8)MEM(req->display,3,h,w)[1][y*dy:y*dy+OF1_TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
            >REMAP(2) DTYPE(UINT8)CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].of1::x_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[I][J][K]; 

            // Blue shows the absolute value of Y.
            >DTYPE(UINT8)MEM(req->display,3,h,w)[2][y*dy:y*dy+OF1_TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
            >REMAP(3) DTYPE(UINT8)CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:OF1_TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=OF1_TILE_DX_DIM:OF1_TILE_DX_DIM+OF1_TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].of1::y_gradient(OF1_TILE_DY_DIM,OF1_TILE_DX_IN_DIM,VECTOR_WIDTH)[I][J][K]; 
         }
      }
   }
}


// Run the gradient and flow passes in order. The optional display
// uses the same local flow vectors as the two signed output planes.

void kernel_of_exe(
   unsigned int req_id,
   unsigned int _input[2],
   unsigned int _x_gradient,
   unsigned int _y_gradient,
   unsigned int _t_gradient,
   unsigned int _x_vect,
   unsigned int _y_vect,
   unsigned int _display,
   unsigned int _spu,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h
) {
   Request req;

   ztaInitPcore(zta_pcore_img);
   ztaInitStream(_spu);

   req.input[0]=_input[0];
   req.input[1]=_input[1];
   req.x_gradient=_x_gradient;
   req.y_gradient=_y_gradient;
   req.t_gradient=_t_gradient;
   req.x_vect=_x_vect;
   req.y_vect=_y_vect;
   req.display=_display;
   req.spu=_spu;
   req.w=_w;
   req.h=_h;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.x_off=_x_off;
   req.y_off=_y_off;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;
   
   ztaDualHartExecute(of_phase_0,&req);
      
   ztaDualHartExecute(of_phase_1,&req);
      
   ztaJobDone(req_id);
}
