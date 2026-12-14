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
#include "canny.h"
#include "canny.p.img"

// Every kernel module must be declared with line below
>DECLARE_MODULE; 

// Canny edge detection. See canny.p for the per-pixel operators.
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
   uint32_t input;
   uint32_t magnitude;
   uint32_t phase;
   uint32_t maxima;
   uint32_t output;
   int threshold_lo;
   int threshold_hi;
   int w;
   int h;
   int src_w;
   int src_h;
   int x_off;
   int y_off;
   int dst_w;
   int dst_h;
} Request;

// Pass 0. A single 3x3 window supplies both Sobel derivatives.
// Write a signed 16-bit magnitude and an 8-bit direction per pixel.

static void canny_phase_0(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h,pad;
   int inputLen;
   uint32_t input,magnitude,phase;
   int x,y,cnt;
   int x_off,y_off;
   int ksz=3;

   x_off=req->x_off;
   y_off=req->y_off;
   pad=(ksz/2);
   // The array loads dx2 columns but advances by dx2-pad. Neighboring
   // cores exchange border columns locally. The next block recomputes
   // the overlap with fresh right neighbors. With four cores, load 16
   // columns and advance 15. The MEM bounds clip the final write.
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
   // Set up each thread's window and the shared Sobel coefficients.
   > EXE_LOCKSTEP(canny::init,NUM_PCORE);
   ztaTaskYield();
   inputLen=req->src_w*req->src_h;
   input=req->input;
   inputLen-=y_off*req->src_w;
   input+=y_off*req->src_w;
   input-=req->src_w*pad;
   inputLen+=req->src_w*pad;
   magnitude=req->magnitude;
   phase=req->phase;

   for(y=from;y < to;y++) {
      for(x=0;x < dxcnt;x++) {
         cnt=NUM_PCORE;
         // Carry the next left border from the previous block's last core.
         if(x>0) {
            >DTYPE(UINT8)PCORE(NUM_PCORE)[0].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(UINT8)PCORE(NUM_PCORE)[cnt-1].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];
         } else {
            // Zero the left border of the first block.
            >DTYPE(INT8)PCORE(NUM_PCORE)[0].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT8(0);
         }
         
         // Finish saving the left border before overwriting the tile.
         >BARRIER;
         
         // Load adjacent columns and stack vertical tiles in vector lanes.
         >CONCURRENT DTYPE(UINT8) FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) PCORE(NUM_PCORE)[II].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(UINT8)MEM(input,inputLen(h,TILE_DY_DIM+,req->src_w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx+x_off:x*dx+dx2+x_off-1];

         // LATEST waits for pending writes to the source registers.
         // Fill right borders from the next core's first columns.
         >DTYPE(UINT8)PCORE(NUM_PCORE)[0:cnt-2].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(UINT8)LATEST PCORE(NUM_PCORE)[1:cnt-1].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
         >DTYPE(UINT8)PCORE(NUM_PCORE)[1:cnt-1].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(UINT8) LATEST PCORE(NUM_PCORE)[0:cnt-2].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

         >BARRIER;
         
         // Only lane zero of the first band lacks rows above the image.
         if(y==0) {
            >DTYPE(INT8)PCORE(NUM_PCORE)[*].canny::inbuf(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT8(0);
         }

         > EXE_LOCKSTEP(canny::calc_gradient,NUM_PCORE);

         ztaTaskYield();

         // Gather lanes and cores in image row order, bounded by MEM.
         >DTYPE(INT16)MEM(magnitude,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].canny::magnitude(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];

         >DTYPE(UINT8)MEM(phase,req->dst_h,req->dst_w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(UINT8) PCORE(NUM_PCORE)[II].canny::phase(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];
	   }
   }
}

// Pass 1. Gather a 3x3 magnitude neighborhood and just the center's
// direction. canny1::calc_maxima selects the two neighbors to compare.
// Subsequent passes read their intermediate planes with row pitch w.

static void canny_phase_1(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h2,pad;
   int magnitudeLen;
   uint32_t magnitude;
   int x,y,cnt;
   int w,h;
   int ksz=3;

   pad=(ksz/2);
   w=req->w;
   h=req->h;
   dx2=NUM_PCORE*TILE_DX_DIM;
   dx=NUM_PCORE*TILE_DX_DIM-pad;
   dy=TILE_DY_DIM*VECTOR_WIDTH;
   dxcnt=(w+dx-1)/dx;
   dycnt=(h+dy-1)/dy;
   h2=(h+TILE_DY_DIM-1)/TILE_DY_DIM;
   if(pid==0) {
      from=0;
      to=(dycnt<=1)?dycnt:dycnt/2;
   } else {
      if(dycnt <= 1)
         return;
      from=dycnt/2;
      to=dycnt;
   }

   // Map each thread to a padded magnitude window and a single phase.
   > EXE_LOCKSTEP(canny1::init,NUM_PCORE);
   ztaTaskYield();

   magnitudeLen=w*h*sizeof(int16_t);
   magnitude=req->magnitude;
   magnitude-=w*pad*sizeof(int16_t);
   magnitudeLen+=w*pad*sizeof(int16_t);

   for(y=from;y < to;y++) {
      for(x=0;x < dxcnt;x++) {
         cnt=NUM_PCORE;

         // Carry the next left border from the previous block's last core.
         if(x>0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(INT16)PCORE(NUM_PCORE)[cnt-1].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];
         } else {
            // Zero the left border of the first block.
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT16(0);
         }
         >BARRIER;
         // Load adjacent columns and stack vertical tiles in vector lanes.
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) DTYPE(INT16) PCORE(NUM_PCORE)[II].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT16)MEM(magnitude,magnitudeLen(h2,TILE_DY_DIM+,w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx:x*dx+dx2-1];

         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT8)PCORE(NUM_PCORE)[II].canny1::phase(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT8)MEM(req->phase,h2,TILE_DY_DIM,w)[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM-1][x*dx:x*dx+dx2-1];

         // Fill right borders from the next core's first columns.
         >DTYPE(INT16)PCORE(NUM_PCORE)[0:cnt-2].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[1:cnt-1].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
         >DTYPE(INT16)PCORE(NUM_PCORE)[1:cnt-1].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[0:cnt-2].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

         >BARRIER;
         
         if(y==0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[*].canny1::magnitude(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT16(0);
         }

         > EXE_LOCKSTEP(canny1::calc_maxima,NUM_PCORE);

         ztaTaskYield();

         // Gather lanes and cores in image row order, bounded by MEM.
         >DTYPE(INT16)MEM(req->maxima,h,w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(INT16)PCORE(NUM_PCORE)[II].canny1::maxima(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];
      }
   }
}

// Pass 2. Read suppressed magnitudes including the one-pixel border.
// Broadcast both thresholds. Write a packed 0 or 255 edge mask.

static void canny_phase_2(void *_p,int pid) {
   Request *req=(Request *)_p;
   int from,to;
   int dx,dx2,dy;
   int dxcnt,dycnt;
   int h2,pad;
   int maximaLen;
   uint32_t maxima;
   int x,y,cnt;
   int w,h;
   int ksz=3;

   pad=(ksz/2);
   w=req->w;
   h=req->h;
   dx2=NUM_PCORE*TILE_DX_DIM;
   dx=NUM_PCORE*TILE_DX_DIM-pad;
   dy=TILE_DY_DIM*VECTOR_WIDTH;
   dxcnt=(w+dx-1)/dx;
   dycnt=(h+dy-1)/dy;
   h2=(h+TILE_DY_DIM-1)/TILE_DY_DIM;
   if(pid==0) {
      from=0;
      to=(dycnt<=1)?dycnt:dycnt/2;
   } else {
      if(dycnt <= 1)
         return;
      from=dycnt/2;
      to=dycnt;
   }

   >DTYPE(INT16)PCORE(NUM_PCORE)[*].canny2::threshold_lo <= INT16(req->threshold_lo); 
   >DTYPE(INT16)PCORE(NUM_PCORE)[*].canny2::threshold_hi <= INT16(req->threshold_hi); 

   // Map the padded maxima window to a single output byte per pixel.
   > EXE_LOCKSTEP(canny2::init,NUM_PCORE);
   ztaTaskYield();

   maximaLen=w*h*sizeof(int16_t);
   maxima=req->maxima;
   maxima-=w*pad*sizeof(int16_t);
   maximaLen+=w*pad*sizeof(int16_t);

   for(y=from;y < to;y++) {
      for(x=0;x < dxcnt;x++) {
         cnt=NUM_PCORE;

         // Carry the next left border from the previous block's last core.
         if(x>0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= 
            >DTYPE(INT16)PCORE(NUM_PCORE)[cnt-1].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM-pad:TILE_DX_DIM+pad-pad-1][:];
         } else {
            // Zero the left border of the first block.
            >DTYPE(INT16)PCORE(NUM_PCORE)[0].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <= INT16(0);
         }
         >BARRIER;
         // Load adjacent columns and stack vertical tiles in vector lanes.
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM+2*pad-1) FOR(II=0:NUM_PCORE-1) FOR(J=pad:pad+TILE_DX_DIM-1) DTYPE(INT16) PCORE(NUM_PCORE)[II].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[I][J][K] <= 
         >DTYPE(INT16)MEM(maxima,maximaLen(h2,TILE_DY_DIM+,w))[y*VECTOR_WIDTH:y*VECTOR_WIDTH+VECTOR_WIDTH-1][0:TILE_DY_DIM+2*pad-1][x*dx:x*dx+dx2-1];

         // Fill right borders from the next core's first columns.
         >DTYPE(INT16)PCORE(NUM_PCORE)[0:cnt-2].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM+pad:TILE_DX_DIM+2*pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[1:cnt-1].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][pad:2*pad-1][:];

         // Fill left borders from the preceding core's last columns.
         >DTYPE(INT16)PCORE(NUM_PCORE)[1:cnt-1].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][0:pad-1][:] <=
         >DTYPE(INT16)LATEST PCORE(NUM_PCORE)[0:cnt-2].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[:][TILE_DX_DIM:TILE_DX_DIM+pad-1][:];

         >BARRIER;
         
         if(y==0) {
            >DTYPE(INT16)PCORE(NUM_PCORE)[*].canny2::maxima(TILE_DY_DIM+2*pad,TILE_DX_DIM+2*pad,VECTOR_WIDTH)[0:pad-1][:][0] <= INT16(0);
         }

         > EXE_LOCKSTEP(canny2::threshold_hysteris,NUM_PCORE);

         ztaTaskYield();

         // Gather lanes and cores in image row order, bounded by MEM.
         >DTYPE(UINT8)MEM(req->output,h,w)[y*dy:y*dy+TILE_DY_DIM*VECTOR_WIDTH-1][x*dx:x*dx+dx2-1] <=
         >CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(I=0:TILE_DY_DIM-1) FOR(II=0:NUM_PCORE-1) FOR(J=0:TILE_DX_DIM-1) DTYPE(UINT8)PCORE(NUM_PCORE)[II].canny2::output(TILE_DY_DIM,TILE_DX_DIM,VECTOR_WIDTH)[I][J][K];
      }
   }
}

// Run both HARTs on each pass before issuing the next one. Intermediate
// planes in DDR let neighbors cross tile and HART boundaries.
void kernel_canny_exe(
   unsigned int req_id,
   unsigned int _input,
   unsigned int _magnitude,
   unsigned int _phase,
   unsigned int _maxima,
   unsigned int _output,
   int _threshold_lo,
   int _threshold_hi,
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
   req.input=_input;
   req.magnitude=_magnitude;
   req.phase=_phase;
   req.maxima=_maxima;
   req.output=_output;
   req.threshold_lo=_threshold_lo;
   req.threshold_hi=_threshold_hi;
   req.w=_w;
   req.h=_h;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.x_off=_x_off;
   req.y_off=_y_off;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;

   ztaDualHartExecute(canny_phase_0,&req);
      
   ztaDualHartExecute(canny_phase_1,&req);

   ztaDualHartExecute(canny_phase_2,&req);
   
   ztaJobDone(req_id);
}
