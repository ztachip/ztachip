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

// Two-pass box resize. The horizontal pass uses a vector of rows and
// one destination column per thread. The vertical pass uses a vector
// of columns and one destination row per thread. The changed traversal
// avoids a separate transpose. Both paths share the byte intermediate
// and the same vertical filter. Finish both horizontal HARTs first.
//
// The fast camera path reads an aligned RGB strip and fuses the crop,
// channel split and horizontal filter. A 420 to 224 conversion advances
// 30 input pixels per 16 output pixels. That is 90 bytes, so recompute
// the prefix for each strip. GraphNodeResize::CreateCropRGB checks the
// read margins and filter geometry. If it declines, keep the separate
// color and planar resize nodes. The two paths must agree byte for byte.

#include <stdbool.h>
#include "../../../base/util.h"
#include "../../../base/ztalib.h"
#include "resize.h"
#include "resize.p.img"

// Separable box resize for planar images. GraphNodeResize::Verify
// precomputes a starting sample and Q8 overlap weights for each of
// 16 output positions. scale_x and scale_y count source samples per
// 16 outputs. Reuse the same filter across lines and channels.
//
// Each HART has its own PCORE registers. ztaTaskYield() switches HARTs
// so DDR transfers can overlap the other HART's local dot products.
// Input transfers round up to a vector. MEM pads missing samples and
// limits each write to the dimensions of the receiving plane.
>DECLARE_MODULE; 

// The public entry point uses RequestBoxResize and resize_box in resize.p.

#define PAD_VALUE 0
#define TILE_DIM_P  (TILE_DIM+TILE_PAD)

extern void mycallback(int);

typedef struct {
   uint32_t input;
   uint32_t output;
   int nchannel;
   uint32_t spu;
   int scale;
   int w;
   int h;
   int x_off;
   int y_off;
   int src_w;
   int src_h;
   int dst_w;
   int dst_h;
   struct {
      uint32_t init;
      uint32_t init2;
      uint32_t scratch;
      int *scale0;
      int *scale1;
      int *scale2;
      int loopstep;
   } ws;
} Request;

typedef struct 
{
   uint32_t input;
   uint32_t output;
   uint32_t temp;
   uint32_t filter[2];
   uint32_t filteri[2];
   int filterLen[2];
   uint32_t spu;
   int nchannel;
   int src_w;
   int src_h;
   int dst_w;
   int dst_h;
   int scale_x;
   int scale_y;
   int rgb_pitch;
} RequestBoxResize;

// Horizontal pass. Core I and lane J select row src_y + I*VECTOR_WIDTH + J.
// Thread tid computes column dst_x + tid. Gather rows into inbuf[sample][lane]
// and write temp[channel][source row][destination column].

void box_resize_horizontal(void *_p,int pid) {
   RequestBoxResize *req=(RequestBoxResize *)_p;
   int ch;
   int np;
   int from,to;
   int src_x,src_y,dst_x,dst_y;
   int src_dx,src_dy,dst_dx,dst_dy;
   int fmt=UINT8;
   int src_dx2;
   int src_w,src_h,dst_w,dst_h;
   uint32_t dst_start;
   uint32_t kfunc[BOX_RESIZE_MAX_FILTER]={0,0,$resize_box::exe3,$resize_box::exe4,$resize_box::exe5,
                                          $resize_box::exe6,$resize_box::exe7,$resize_box::exe8};
   np=NUM_PCORE;

   // Advance by the actual source span, even when a load is rounded up.

   src_dx=req->scale_x;
   src_dx2=ROUND(src_dx,VECTOR_WIDTH);
   src_dy=VECTOR_WIDTH*NUM_PCORE;
   dst_dx=NUM_THREAD_PER_CORE;
   dst_dy=VECTOR_WIDTH*NUM_PCORE;
   src_w=req->src_w;
   src_h=req->src_h;
   dst_w=req->dst_w;
   dst_h=req->src_h;

   // A 420 -> 224 resize advances 30 bytes but loads 32. Both
   // strides must divide into AXI-safe spans. An aligned first row
   // says nothing about the next row. The intermediate is a new
   // plane with a different base and pitch. No pixels are inserted.
   int inAlign=req->input|src_w|src_dx|src_dx2, outAlign=req->temp|dst_w|dst_dx;
   int inSpan=inAlign&-inAlign, outSpan=outAlign&-outAlign;

   // Split on complete groups of rows to keep both HARTs on tile boundaries.

   if(pid==0) {
      from=0;
      to=(src_h/2);
      to=ROUND(to,src_dy);
      dst_start=0;
   } else {
      from=(src_h/2);
      from=ROUND(from,src_dy);
      to=src_h;
      dst_start=(from/src_dy)*dst_dy;
   }

   // Broadcast the 16 per-thread filter records to every core once.
   // kfunc selects the unrolled 3..8 tap worker for the horizontal axis.
   >DTYPE(INT16)PCORE(np)[*].THREAD[:].resize_box::filter <= DTYPE(INT16)MEM(req->filter[0])[0:BOX_RESIZE_MAX_FILTER*NUM_THREAD_PER_CORE-1];
   >DTYPE(UINT8)PCORE(np)[*].THREAD[:].resize_box::init.filteri <= DTYPE(UINT8)MEM(req->filteri[0])[0:NUM_THREAD_PER_CORE-1];

   >EXE_LOCKSTEP(resize_box::init,np);

   ztaTaskYield();


   for(ch=0;ch < req->nchannel;ch++) {
      for(src_y=from,dst_y=dst_start;src_y < to;src_y+=src_dy,dst_y+=dst_dy) {
         for(src_x=0,dst_x=0;src_x < src_w;src_x+=src_dx,dst_x+=dst_dx) {
            
            // CONCURRENT loads register banks in parallel and can use
            // scratch SRAM to reorder the input into vectors of rows.

            > DTYPE(fmt) CONCURRENT FOR(I=0:np-1) FOR(J=0:VECTOR_WIDTH-1) PCORE(np)[I].resize_box::inbuf(BOX_RESIZE_MAX_INBUF/8,8,VECTOR_WIDTH)[0:src_dx2/8-1][:][J] <= DTYPE(fmt)MEM(req->input,req->nchannel,src_h,src_w/inSpan,inSpan)[ch][src_y:src_y+src_dy-1][src_x/inSpan:(src_x+src_dx2)/inSpan-1][:];

            > EXE_LOCKSTEP(kfunc[req->filterLen[0]-1],np);

            ztaTaskYield();

            // Normalize via SPU table 0 before storing the byte intermediate.

            > DTYPE(fmt) MEM(req->temp,req->nchannel,dst_h,dst_w/outSpan,outSpan)[ch][dst_y:dst_y+dst_dy-1][dst_x/outSpan:(dst_x+dst_dx)/outSpan-1][:] <= REMAP(0) DTYPE(fmt) CONCURRENT FOR(I=0:np-1) FOR(J=0:VECTOR_WIDTH-1) PCORE(np)[I].resize_box::outbuf(BOX_RESIZE_MAX_OUTBUF/8,8,VECTOR_WIDTH)[0:dst_dx/8-1][:][J];
         }
      }
   }
}

// A cropped camera row can start in the middle of a beat and the
// 30-pixel advance changes that offset on every tile. The original
// 640 -> crop 420 -> 224 path paid for 529200 bytes of planar DDR
// output and tiny deinterleave bursts before doing any filtering.
// Load 112 bytes starting at the previous 16-byte boundary. Even at
// skip=15, three taps ending at source pixel 31 fit. The graph checks
// both guard margins, the row pitch and complete 16-output tiles.
// Keep x on the outside so one skip upload serves every row group.
// The byte intermediate has the SAME layout as box_resize_horizontal.
static void box_resize_rgb(void *arg,int pid) {
   RequestBoxResize *req=(RequestBoxResize *)arg;
   int np=NUM_PCORE, rows=VECTOR_WIDTH*NUM_PCORE;
   int h=req->src_h,w=req->dst_w,pitch=req->rgb_pitch;
   int mid=ROUND(h/2,rows);
   int from=pid?mid:0, to=pid?h:mid;
   if(to>h) to=h;
   > DTYPE(INT16)PCORE(np)[*].THREAD[:].resize_rgb::filter <= DTYPE(INT16)MEM(req->filter[0])[0:BOX_RESIZE_MAX_FILTER*NUM_THREAD_PER_CORE-1];
   > DTYPE(UINT8)PCORE(np)[*].THREAD[:].resize_rgb::init.filteri <= DTYPE(UINT8)MEM(req->filteri[0])[0:NUM_THREAD_PER_CORE-1];
   > EXE_LOCKSTEP(resize_rgb::init,np);
   ztaTaskYield();
   for(int x=0;x<w/16;x++) {
      uint32_t begin=req->input+x*3*req->scale_x;
      int skip=begin&15;
      uint32_t aligned=begin-skip;
      // This is a private entry argument. Use [:] on BOTH axes.
      // A constant written via THREAD[*] left pixel 1 incorrect.
      // PCORE[*].THREAD[:] still failed at byte 912. The filter
      // uploads above multicast actual MEM data and can use [*].
      > DTYPE(INT16)PCORE(np)[:].THREAD[:].resize_rgb::exe3.skip <= INT16(skip);
      for(int y=from;y<to;y+=rows) {
         > DTYPE(UINT8) CONCURRENT FOR(I=0:np-1) FOR(J=0:7) PCORE(np)[I].resize_rgb::inbuf(BOX_RGB_BYTES/8,8,8)[:][:][J] <=
         > DTYPE(UINT8)MEM(aligned,h,pitch/16,16)[y:y+rows-1][0:BOX_RGB_BYTES/16-1][:];
         > EXE_LOCKSTEP(resize_rgb::exe3,np);
         ztaTaskYield();
         > DTYPE(UINT8)MEM(req->temp,3,h,w/16,16)[:][y:y+rows-1][x][:] <=
         > REMAP(0) DTYPE(UINT8) CONCURRENT FOR(C=0:2) FOR(I=0:np-1) FOR(J=0:7)
         > PCORE(np)[I].resize_rgb::outbuf(3,2,8,8)[C][:][:][J];
      }
   }
}

// Vertical pass. The same worker now sees columns in its lanes.
// Core I and lane J select column src_x + I*VECTOR_WIDTH + J. Thread
// tid computes row dst_y + tid. Changing transfer order avoids a separate
// transpose of the intermediate image in DDR.

void box_resize_vertical(void *_p,int pid) {
   RequestBoxResize *req=(RequestBoxResize *)_p;
   int ch;
   int np;
   int from,to;
   int src_x,src_y,dst_x,dst_y;
   int src_dx,src_dy,dst_dx,dst_dy;
   int fmt=UINT8;
   int src_dy2,dst_dy2;
   int src_w,src_h,dst_w,dst_h;
   uint32_t dst_start;
   uint32_t kfunc[BOX_RESIZE_MAX_FILTER]={0,0,$resize_box::exe3,$resize_box::exe4,$resize_box::exe5,
                                          $resize_box::exe6,$resize_box::exe7,$resize_box::exe8};
   np=NUM_PCORE;

   // Read the horizontally resized plane at its new width.

   src_dy=req->scale_y;
   src_dy2=ROUND(src_dy,VECTOR_WIDTH);
   src_dx=VECTOR_WIDTH*NUM_PCORE;
   dst_dy=NUM_THREAD_PER_CORE;
   dst_dy2=ROUND(dst_dy,VECTOR_WIDTH);
   dst_dx=VECTOR_WIDTH*NUM_PCORE;
   src_w=req->dst_w;
   src_h=req->src_h;
   dst_w=src_w;
   dst_h=req->dst_h;

   // The vertical pass now reads the intermediate. Recompute
   // alignment for its new 32-column tile and the final tensor.
   int inAlign=req->temp|src_w|src_dx, outAlign=req->output|dst_w|dst_dx;
   int inSpan=inAlign&-inAlign, outSpan=outAlign&-outAlign;

   // Split on complete groups of columns.

   if(pid==0) {
      from=0;
      to=(src_w/2);
      to=ROUND(to,src_dx);
      dst_start=0;
   } else {
      from=(src_w/2);
      from=ROUND(from,src_dx);
      to=src_w;
      dst_start=(from/src_dx)*dst_dx;
   }
   
   // Reload the filter records for the vertical axis.
   >DTYPE(INT16)PCORE(np)[*].THREAD[:].resize_box::filter <= DTYPE(INT16)MEM(req->filter[1])[0:BOX_RESIZE_MAX_FILTER*NUM_THREAD_PER_CORE-1];
   >DTYPE(UINT8)PCORE(np)[*].THREAD[:].resize_box::init.filteri <= DTYPE(UINT8)MEM(req->filteri[1])[0:NUM_THREAD_PER_CORE-1];

   >EXE_LOCKSTEP(resize_box::init,np);

   ztaTaskYield();

   for(ch=0;ch < req->nchannel;ch++) {
      for(src_x=from,dst_x=dst_start;src_x < to;src_x+=src_dx,dst_x+=dst_dx) {
       
         for(src_y=0,dst_y=0;src_y < src_h;src_y+=src_dy,dst_y+=dst_dy) {
            
            // Consecutive source rows go to consecutive local sample slots.

            > DTYPE(fmt) FOR(K=0:src_dy2-1) FOR(I=0:np-1) FOR(J=0:VECTOR_WIDTH-1) PCORE(np)[I].resize_box::inbuf[K][J] <= DTYPE(fmt) MEM(req->temp,req->nchannel,src_h,src_w/inSpan,inSpan)[ch][src_y:src_y+src_dy2-1][src_x/inSpan:(src_x+src_dx)/inSpan-1][:];
            
            > EXE_LOCKSTEP(kfunc[req->filterLen[1]-1],np);

            ztaTaskYield();

            // SPU table 1 normalizes the vertical sum before the final store.

            > DTYPE(fmt)MEM(req->output,req->nchannel,dst_h,dst_w/outSpan,outSpan)[ch][dst_y:dst_y+dst_dy2-1][dst_x/outSpan:(dst_x+dst_dx)/outSpan-1][:] <= REMAP(1) DTYPE(fmt) FOR(K=0:dst_dy2-1) FOR(I=0:np-1) FOR(J=0:VECTOR_WIDTH-1) PCORE(np)[I].resize_box::outbuf[K][J];
         }
      }
   }
}

// Both HARTs submit their horizontal tiles before the vertical pass
// reads across the resulting rows in the byte intermediate.

void kernel_resize_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _temp,
   unsigned int _filter_0,
   unsigned int _filter_1,
   unsigned int _filteri_0,
   unsigned int _filteri_1,
   int _filterLen_0,
   int _filterLen_1,
   unsigned int _spu,
   int _nchannel,
   int _src_w,
   int _src_h,
   int _dst_w,
   int _dst_h,
   int _scale_x,
   int _scale_y,
   int _rgb_pitch
) 
{
   RequestBoxResize req;
   
   ztaInitPcore(zta_pcore_img);
   ztaInitStream(_spu);
        
   req.input=_input;
   req.output=_output;
   req.temp=_temp;
   req.filter[0]=_filter_0;
   req.filter[1]=_filter_1;
   req.filteri[0]=_filteri_0;
   req.filteri[1]=_filteri_1;
   req.filterLen[0]=_filterLen_0;
   req.filterLen[1]=_filterLen_1;
   req.spu=_spu;
   req.nchannel=_nchannel;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;
   req.scale_x=_scale_x;
   req.scale_y=_scale_y;
   req.rgb_pitch=_rgb_pitch;

   // Resize horizontally 

   ztaDualHartExecute(_rgb_pitch?box_resize_rgb:box_resize_horizontal,&req);
      
   // Then resize vertically

   ztaDualHartExecute(box_resize_vertical,&req);
           
   ztaJobDone(_req_id);
}
