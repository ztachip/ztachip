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

// Color conversion, layout changes and RGB strip transfers. color.p
// owns the pixel arithmetic. This file owns the byte addresses, clipping
// and channel order. For the generic camera crop, keep the original row
// pitch even when only the middle square is selected. Plane offsets in
// the destination depend on the output canvas, not the cropped width.
//
// When converting an entire RGB camera frame to planar RGB, the
// source and the three output planes can have different page offsets.
// A camera allocation may be eight bytes past an AXI beat. Even a
// 640 x 480 frame with page-sized planes can then straddle a 4 KiB
// boundary inside a tile. Split only a crossing tile into contiguous
// power-of-two spans. This changes the DMA shape, not the lane order.
//
// The optimized classifier usually splits RGB in resize.m. The separate
// color path remains the reference for unsupported crop geometry. A
// preview label uses kernel_rgb16_strip to gather glyphs through SCRATCH
// without launching color.p. Keep the gather and drain barriers because
// a following strip can reuse exactly the same storage.
//
// The color regression after depthwise convolution was sensitive to
// the last SCATTER writes reaching PCORE before EXEC. That dependency
// belongs to dp_fetch.vhd. Delaying this kernel with unrelated work can
// hide the failure. Preserve the CNN followed by color test sequence.

#include <stdbool.h>
#include "../../../base/ztalib.h"
#include "color.h"
#include "color.p.img"

// Color conversion and layout changes. See color.p for pixel arithmetic.
// Each HART has separate PCORE registers. After an EXE_LOCKSTEP sequence,
// ztaTaskYield() lets the other HART transfer a tile while this one
// computes locally. CONCURRENT accesses register banks in parallel and
// can use scratch SRAM to reorder data between DDR and vector lanes.
//
// Full frames are flattened and split by pixel count. In each transfer,
// lane K of core JJ gets linear block K*NUM_PCORE + JJ. For a crop the
// HARTs split rows and use a PCORE_DY x PCORE_DX grid. Lane K of core
// [X][JJ] gets row X*VECTOR_WIDTH + K and horizontal block JJ within
// the tile. Each thread handles one pixel or one YUYV pair per lane.
// MEM dimensions bound the reads and writes at the edges of a tile.
>DECLARE_MODULE; 

extern void mycallback(int parm2);

#define PCORE_DX  4
#define PCORE_DY  (NUM_PCORE/PCORE_DX)

#define ZZZ 8

typedef struct {
   uint32_t input;
   uint32_t output;
   uint32_t spu;
   int w;
   int h;
   int src_w;
   int src_h;
   int x_off;
   int y_off;
   int dst_x;
   int dst_y;
   int dst_w;
   int dst_h;
   int dst_channel_fmt;
   int dst_channel_color;
} RequestColor;

typedef struct {
   uint32_t input;
   uint32_t output;
   int w;
   int h;
   int src_w;
   int src_h;
   int x_off;
   int y_off;
   int dst_x;
   int dst_y;
   int dst_w;
   int dst_h;
   int src_channel_fmt;
   int src_channel_color;
   int dst_channel_fmt;
   int dst_channel_color;
   uint32_t equalize;
} RequestCopy;

// YUYV 4:2:2. One lane of one thread owns Y0,U,Y1,V. A core covers
// 32 adjacent pixels per lane. Start on an even column to keep each
// pair intact. The final worker selects RGB/BGR and packed/planar layout.

static void yuyv2rgb(void *_p,int pid) {
   RequestColor *req=(RequestColor *)_p;
   int x,y;
   int x2,y2;
   int step_x,step_y,step2_x,step2_y;
   int dx,dy,dx2,dy2;
   int w,h,pixelBytePerChannel;
   uint32_t input,output;
   int x_off,y_off;
   int src_w,src_h;
   uint32_t output1;
   uint32_t output2;
   bool clip;

   pixelBytePerChannel=(req->dst_channel_fmt==kChannelFmtInterleave)?RGB_PIXEL_SIZE:1;
   x_off=req->x_off;
   if(x_off&1)
      ztaAbort(0);
   x_off=x_off*YUYV_PIXEL_SIZE;
   y_off=req->y_off;

   if( req->src_w==req->w &&
       req->src_h==req->h ) {
      // Flatten the frame so a transfer can span row boundaries.
      clip=false;
      w=req->w*req->h;
      h=1;
      src_w=req->src_h*req->src_w*YUYV_PIXEL_SIZE;
      src_h=1;
      step_x = PIXEL_PER_THREAD*YUYV_PIXEL_SIZE*NUM_THREAD_PER_CORE*VECTOR_WIDTH*NUM_PCORE;
      step_y = 1;
      step2_x = PIXEL_PER_THREAD*NUM_THREAD_PER_CORE*pixelBytePerChannel*VECTOR_WIDTH*NUM_PCORE;
      step2_y = 1;
      input=req->input;
      output=req->output;
      dx=(w/2)*h*YUYV_PIXEL_SIZE;
      dy=1;
      dx2=(w/2)*pixelBytePerChannel;
      dy2=1;
      if(pid==1) {
         dx=(w-w/2)*h*YUYV_PIXEL_SIZE;;
         dx2=(w-w/2)*pixelBytePerChannel;
         input+=(w/2)*h*YUYV_PIXEL_SIZE;
         output+=(w/2)*pixelBytePerChannel;
      }
   } else {
      clip=true;
      w=req->w;
      h=req->h;
      // Keep the source pitch and use a separate row per vector lane.
      src_w=req->src_w*YUYV_PIXEL_SIZE;
      src_h=req->src_h;
      step_x = PIXEL_PER_THREAD*YUYV_PIXEL_SIZE*NUM_THREAD_PER_CORE*PCORE_DX;
      step_y = VECTOR_WIDTH*PCORE_DY;
      step2_x = PIXEL_PER_THREAD*NUM_THREAD_PER_CORE*PCORE_DX*pixelBytePerChannel;
      step2_y = VECTOR_WIDTH*PCORE_DY;
      input=req->input;
      output=req->output;
      dx=w*YUYV_PIXEL_SIZE;
      dy=h/2;
      dx2=w*pixelBytePerChannel;
      dy2=h/2;
      if(pid==1) {
         dy=h-h/2;
         dy2=h-h/2;
         input+=src_w*(h/2);
         output+=w*(h/2)*pixelBytePerChannel;
      }
   }

   if(req->dst_channel_fmt==kChannelFmtInterleave) {
      > EXE_LOCKSTEP(yuyv2rgb::init_interleave,NUM_PCORE);
   } else {
      > EXE_LOCKSTEP(yuyv2rgb::init_split,NUM_PCORE);
   }
   output1=output+w*h;
   output2=output+2*w*h;
   for(y=0,y2=0;
       y < dy;
       y+=step_y,y2+=step2_y) {
      for(x=0,x2=0;
       x < dx;
       x += step_x,x2+=step2_x) {
         if(clip) {
            > DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].yuyv2rgb::yuyv(YUYV_BUF_SIZE/8,8,8)[:][:][K] <= DTYPE(UINT8)MEM(input,src_h,src_w)[y+y_off:y+y_off+step_y-1][x+x_off:x+x_off+step_x-1];
         } else {
            > DTYPE(UINT8) CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].yuyv2rgb::yuyv(YUYV_BUF_SIZE/8,8,8)[:][:][K] <= DTYPE(UINT8)MEM(input,src_h,src_w)[y+y_off][x+x_off:x+x_off+step_x-1];
         }
         > EXE_LOCKSTEP(yuyv2rgb::convert,NUM_PCORE);
         if(req->dst_channel_fmt==kChannelFmtInterleave) {
            if(req->dst_channel_color==kChannelColorBGR) {
               > EXE_LOCKSTEP(yuyv2rgb::final_bgr_interleave,NUM_PCORE);
            } else {
               > EXE_LOCKSTEP(yuyv2rgb::final_rgb_interleave,NUM_PCORE);
            }
         } else {
            if(req->dst_channel_color==kChannelColorBGR) {
               > EXE_LOCKSTEP(yuyv2rgb::final_bgr_split,NUM_PCORE);
            } else {
               > EXE_LOCKSTEP(yuyv2rgb::final_rgb_split,NUM_PCORE);
            }
         }
         ztaTaskYield();
         // REMAP(0) maps the signed channel values during the store.
         // Plane offsets use the size of the entire crop across both HARTs.
         if(req->dst_channel_fmt==kChannelFmtInterleave) {
            if(clip) {
               > DTYPE(UINT8)MEM(output,dy2,dx2)[y2:y2+step2_y-1][x2:x2+step2_x-1] <=  REMAP(0) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].yuyv2rgb::rgb(RGB_BUF_SIZE/8,8,8)[:][:][L];
            } else {
               > DTYPE(UINT8)MEM(output,dy2,dx2)[y2][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].yuyv2rgb::rgb(RGB_BUF_SIZE/8,8,8)[:][:][L];
            }
         } else {
            if(clip) {
               > DTYPE(UINT8)MEM(output,(dx2*dy2)(dy2,dx2))[y2:y2+step2_y-1][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[0][:][:][L];
               > DTYPE(UINT8)MEM(output1,(dx2*dy2)(dy2,dx2))[y2:y2+step2_y-1][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[1][:][:][L];
               > DTYPE(UINT8)MEM(output2,(dx2*dy2)(dy2,dx2))[y2:y2+step2_y-1][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[2][:][:][L];
            } else {
               > DTYPE(UINT8)MEM(output,(dx2*dy2)(dy2,dx2))[y2][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[0][:][:][L];
               > DTYPE(UINT8)MEM(output1,(dx2*dy2)(dy2,dx2))[y2][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[1][:][:][L];
               > DTYPE(UINT8)MEM(output2,(dx2*dy2)(dy2,dx2))[y2][x2:x2+step2_x-1] <= REMAP(0) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].yuyv2rgb::rgb(3,RGB_BUF_SIZE/24,8,8)[2][:][:][L];
            }
         }
      }
   }
}


// Copy a rectangle with optional color conversion and layout change.
// The same input and output pixel coordinates are used relative to the
// two origins. A full core handles 16 pixels per lane without resampling.

// Gen1 320 board total for the input pack was 1585 us. The detector reuses
// this worker to transpose planar RGB and subtract 128 in the output stream.
// Keep the three planes contiguous on reads. Shorten a transfer if the
// source window would straddle a page even when the plane size is aligned.
static void copy(void *_p,int pid) {
   RequestCopy *req=(RequestCopy *)_p;
   int f;
   int x,y;
   int x2,y2,x2_off,y2_off;
   int step_x,step_y,step2_x,step2_y;
   int dx,dy,dx2,dy2;
   int w,h;
   int src_pixel_size,dst_pixel_size;
   uint32_t input,output;
   int x_off,y_off;
   int src_w,src_h;
   int equalize=(req->equalize==0)?-1:0;
   bool clip;
   int output2;
   int output3;

   src_pixel_size=(req->src_channel_fmt==kChannelFmtInterleave)?RGB_PIXEL_SIZE:1;
   dst_pixel_size=(req->dst_channel_fmt==kChannelFmtInterleave)?RGB_PIXEL_SIZE:1;
   input=req->input;
   output=req->output;


   if(req->src_w==req->w && req->src_h==req->h &&
      req->dst_w==req->w && req->dst_h==req->h) {
      // Equal dimensions select the linear path and ignore the offsets.
      clip=false;
      w=req->w*req->h;
      h=1;
      src_w=w*src_pixel_size;
      src_h=1;
      x_off=0;
      y_off=0;   
      step_x = src_pixel_size*NUM_THREAD_PER_CORE*NUM_PCORE*VECTOR_WIDTH;
      step_y = 1;
      step2_x = NUM_THREAD_PER_CORE*NUM_PCORE*dst_pixel_size*VECTOR_WIDTH;
      step2_y = 1;

      dx=(w/2)*src_pixel_size;
      dy=1;
      dx2=(w/2)*dst_pixel_size;
      dy2=1;
      y2_off=0;
      x2_off=0;
      if(pid==1) {
         dx=(w-w/2)*src_pixel_size;
         dx2=(w-w/2)*dst_pixel_size;
         input+=(w/2)*src_pixel_size;
         output+=(w/2)*dst_pixel_size;
      }
   } else {
      // Keep both pitches and convert horizontal offsets from pixels to bytes.
      clip=true;
      w=req->w;
      h=req->h;
      src_w=req->src_w*src_pixel_size;
      src_h=req->src_h;
      x_off=req->x_off;
      x_off=x_off*src_pixel_size;
      y_off=req->y_off;   
      step_x = src_pixel_size*NUM_THREAD_PER_CORE*PCORE_DX;
      step_y = VECTOR_WIDTH*PCORE_DY;
      step2_x = NUM_THREAD_PER_CORE*PCORE_DX*dst_pixel_size;
      step2_y = VECTOR_WIDTH*PCORE_DY;
	   dx=w*src_pixel_size;
      dy=h/2;
      dx2=req->dst_w*dst_pixel_size;
      dy2=req->dst_h;
      x2_off=req->dst_x*dst_pixel_size;
      y2_off=req->dst_y;
      if(pid==1) {
         dy=h-h/2;
         input+=src_w*(h/2);
         y2_off+=h/2;
      }
   }

   // Choose the worker once. Each tile combines layout conversion with
   // channel reordering or grayscale conversion in one register pass.
   int src_channel_fmt,dst_channel_fmt;
   int src_channel_color,dst_channel_color;
 
   src_channel_fmt=req->src_channel_fmt;
   dst_channel_fmt=req->dst_channel_fmt;
   src_channel_color=req->src_channel_color;
   dst_channel_color=req->dst_channel_color;

   if(src_channel_fmt==kChannelFmtSingle && dst_channel_fmt==kChannelFmtInterleave) {
      f=$copy::split_mono2interleave_mono;
   } else if(src_channel_fmt==kChannelFmtInterleave && dst_channel_fmt==kChannelFmtSplit) {
      if(src_channel_color!=kChannelColorMono && dst_channel_color==kChannelColorMono) {
         if(src_channel_color==kChannelColorRGB)
            f=$copy::interleaveRGB2split_mono;
         else
            f=$copy::interleaveBGR2split_mono;
      } else if(src_channel_color==dst_channel_color) {
         f=$copy::interleave2split;
      } else {
         f=$copy::interleave2split_reverse;
      }
   } else if(src_channel_fmt==kChannelFmtSplit && dst_channel_fmt==kChannelFmtInterleave) {
      if(src_channel_color!=kChannelColorMono && dst_channel_color==kChannelColorMono) {
         if(src_channel_color==kChannelColorRGB)
            f=$copy::splitRGB2interleave_mono;
         else
            f=$copy::splitBGR2interleave_mono;
      } else if(src_channel_color==dst_channel_color) {
         f=$copy::split2interleave;
      } else {
         f=$copy::split2interleave_reverse;
      }
   } else if(src_channel_fmt==kChannelFmtSplit && dst_channel_fmt==kChannelFmtSplit) {
      if(src_channel_color!=kChannelColorMono && dst_channel_color==kChannelColorMono) {
         if(src_channel_color==kChannelColorRGB)
            f=$copy::splitRGB2split_mono;
         else
            f=$copy::splitBGR2split_mono;
      } else if(src_channel_color==dst_channel_color) {
         f=$copy::split2split;
      } else {
         f=$copy::split2split_reverse;
      }
   } else if(src_channel_fmt==kChannelFmtSingle && dst_channel_fmt==kChannelFmtSingle) {
      f=$copy::mono2mono;
   } else if(src_channel_fmt==kChannelFmtInterleave && dst_channel_fmt==kChannelFmtSingle) {
      if(src_channel_color==kChannelColorRGB)
         f=$copy::interleaveRGB2mono;
      else
         f=$copy::interleaveBGR2mono;
   } else if(src_channel_fmt==kChannelFmtSplit && dst_channel_fmt==kChannelFmtSingle) {
      if(src_channel_color==kChannelColorRGB)
         f=$copy::splitRGB2mono;
      else
         f=$copy::splitBGR2mono;
   } else {
      if(src_channel_color!=kChannelColorMono && dst_channel_color==kChannelColorMono) {
         if(src_channel_color==kChannelColorRGB)
            f=$copy::interleaveRGB2interleave_mono;
         else
            f=$copy::interleaveBGR2interleave_mono;
      } else if(src_channel_color==dst_channel_color) {
         f=$copy::interleave2interleave;
      } else {
         f=$copy::interleave2interleave_reverse;
      }
   }

   // Each thread sets its source and destination pointers once per HART.
   if(src_channel_fmt==kChannelFmtInterleave) {
      > EXE_LOCKSTEP(copy::in_interleave_init,NUM_PCORE);
   } else {
      > EXE_LOCKSTEP(copy::in_split_init,NUM_PCORE);
   }
   if(dst_channel_fmt==kChannelFmtInterleave) {
      > EXE_LOCKSTEP(copy::out_interleave_init,NUM_PCORE);
   } else {
      > EXE_LOCKSTEP(copy::out_split_init,NUM_PCORE);
   }
   ztaTaskYield();
   
   // Split output planes start w*h bytes apart, even for a cropped copy.
   output2=output+w*h;
   output3=output+2*w*h;

   // A centered crop of a 640-wide RGB camera can start at byte
   // 330 of a row. Even an aligned frame then has a 192-byte tile
   // crossing a 4 KiB AXI page. Split only the inner range into the
   // widest common power-of-two spans. The outer ranges still clip
   // the last tile against the image. Include the plane offset on
   // output because all three channels share the same descriptor.
   int inAlign=input|src_w|x_off|step_x;
   int inSpan=inAlign&-inAlign;
   int outAlign=output|dx2|x2_off|step2_x|(w*h);
   int outSpan=outAlign&-outAlign;
   for(y=0,y2=y2_off;
       y < dy;
       y+=step_y,y2+=step2_y) {
      for(x=0,x2=x2_off;
         x < dx;
         x += step_x,x2+=step2_x) {
         if(src_channel_fmt==kChannelFmtInterleave) {
            if(clip) {
               > DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::in(RGB2RGB_BUF_SIZE/ZZZ,ZZZ,8)[:][:][K] <= DTYPE(UINT8)MEM(input,src_h,src_w/inSpan,inSpan)[y+y_off:y+y_off+step_y-1][(x+x_off)/inSpan:(x+x_off+step_x)/inSpan-1][:];
            } else if(((input+x)&4095)+step_x>4096) {
               > DTYPE(UINT8) CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::in(RGB2RGB_BUF_SIZE/ZZZ,ZZZ,8)[:][:][K] <= DTYPE(UINT8)MEM(input,src_w/inSpan,inSpan)[x/inSpan:(x+step_x)/inSpan-1][:];
            } else {
               > DTYPE(UINT8) CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::in(RGB2RGB_BUF_SIZE/ZZZ,ZZZ,8)[:][:][K] <= DTYPE(UINT8)MEM(input,src_h,src_w)[y+y_off][x+x_off:x+x_off+step_x-1];
            }
         } else {
            if(src_channel_fmt==kChannelFmtSingle) {
               if(clip) {
                  > DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::in(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[0][:][:][K] <= DTYPE(UINT8) MEM(input,src_h,src_w)[y+y_off:y+y_off+step_y-1][x+x_off:x+x_off+step_x-1];
               } else {
                  > DTYPE(UINT8) CONCURRENT FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::in(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[0][:][:][K] <= DTYPE(UINT8) MEM(input,src_h,src_w)[y+y_off][x+x_off:x+x_off+step_x-1];
               }
            } else {
               if(clip) {
                  > DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(K=0:VECTOR_WIDTH-1) FOR(LL=0:2) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::in(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[LL][:][:][K] <= DTYPE(UINT8) FOR(MM=y+y_off:y+y_off+step_y-1) FOR(KK=0:2) MEM(input,3,src_h,src_w)[KK][MM][x+x_off:x+x_off+step_x-1];
               } else if((src_w&4095)==0 && ((input+x)&4095)+step_x>4096) {
                  // A resized YOLO plane occupies whole pages but the
                  // allocator may give it an eight-byte starting offset.
                  // Only split a tile that straddles a page boundary.
                  int base=(input+x)|step_x;
                  int span=base & -base;
                  > DTYPE(UINT8) CONCURRENT FOR(LL=0:2) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::in(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[LL][:][:][K] <= DTYPE(UINT8) FOR(KK=0:2) MEM(input,3,src_w/span,span)[KK][x/span:(x+step_x)/span-1][:];
               } else {
                  > DTYPE(UINT8) CONCURRENT FOR(LL=0:2) FOR(K=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::in(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[LL][:][:][K] <= DTYPE(UINT8) FOR(KK=0:2) MEM(input,3,src_h,src_w)[KK][y+y_off][x+x_off:x+x_off+step_x-1];
               }
            }
         }

         > EXE_LOCKSTEP(f,NUM_PCORE);

         ztaTaskYield();

         // Apply SPU table 0 on store if requested. A value of -1 bypasses it.
         if(dst_channel_fmt==kChannelFmtInterleave) {
            if(clip) {
               > DTYPE(UINT8)MEM(output,dy2,dx2)[y2:y2+step2_y-1][x2:x2+step2_x-1] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::out(RGB2RGB_BUF_SIZE/ZZZ,ZZZ,8)[:][:][L];
            } else {
               > DTYPE(UINT8)MEM(output,dy2,dx2)[y2][x2:x2+step2_x-1] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(RGB2RGB_BUF_SIZE/ZZZ,ZZZ,8)[:][:][L];
            }
         } else {
            if(clip) {
               > DTYPE(UINT8)MEM(output,dy2,dx2/outSpan,outSpan)[y2:y2+step2_y-1][x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[0][:][:][L];
            } else if(((output+x2)&4095)+step2_x>4096) {
               > DTYPE(UINT8)MEM(output,dx2/outSpan,outSpan)[x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[0][:][:][L];
            } else {
               > DTYPE(UINT8)MEM(output,dy2,dx2)[y2][x2:x2+step2_x-1] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[0][:][:][L];
            }
            if(dst_channel_fmt!=kChannelFmtSingle) {
               if(clip) {
                  > DTYPE(UINT8)MEM(output2,dy2,dx2/outSpan,outSpan)[y2:y2+step2_y-1][x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[1][:][:][L];
                  > DTYPE(UINT8)MEM(output3,dy2,dx2/outSpan,outSpan)[y2:y2+step2_y-1][x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(X=0:PCORE_DY-1) FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:PCORE_DX-1) PCORE(PCORE_DY,PCORE_DX)[X][JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[2][:][:][L];
               } else if(((output2+x2)&4095)+step2_x>4096 ||
                         ((output3+x2)&4095)+step2_x>4096) {
                  > DTYPE(UINT8)MEM(output2,dx2/outSpan,outSpan)[x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[1][:][:][L];
                  > DTYPE(UINT8)MEM(output3,dx2/outSpan,outSpan)[x2/outSpan:(x2+step2_x)/outSpan-1][:] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[2][:][:][L];
               } else {
                  > DTYPE(UINT8)MEM(output2,dy2,dx2)[y2][x2:x2+step2_x-1] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[1][:][:][L];
                  > DTYPE(UINT8)MEM(output3,dy2,dx2)[y2][x2:x2+step2_x-1] <= REMAP(equalize) DTYPE(UINT8) CONCURRENT FOR(L=0:VECTOR_WIDTH-1) FOR(JJ=0:NUM_PCORE-1) PCORE(NUM_PCORE)[JJ].copy::out(3,RGB2RGB_BUF_SIZE/(3*ZZZ),ZZZ,8)[2][:][:][L];
               }
            }
         }
      }
   }
} 


// kernel_copy_exe supports independent source and destination origins.

// Gen1 320 board totals include 1585 us for pack and 25496 us for nine
// camera/display updates. Neither isolates this dispatcher's overhead.
// An unchanged full RGB frame can travel through SCRATCH with MCORE alone.
// Bypass PCORE only on the identity case so the detector's stream mapping
// and the clipped or reformatted views still run in the general path.
void kernel_copy_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   int _w,
   int _h,
   int _src_channel_fmt,
   int _src_channel_color,
   int _dst_channel_fmt,
   int _dst_channel_color,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h,
   unsigned int _equalize)
{
   RequestCopy req;

   // An uncropped RGB camera frame can go straight through the full
   // 16-byte scratch port. Keep conversions and placement on the usual path.
   if(!_equalize && _src_channel_fmt==kChannelFmtInterleave &&
      _dst_channel_fmt==kChannelFmtInterleave && _src_channel_color==kChannelColorRGB &&
      _dst_channel_color==kChannelColorRGB && !_x_off && !_y_off && !_dst_x && !_dst_y &&
      _src_w==_w && _dst_w==_w && _src_h==_h && _dst_h==_h && (_w&15)==0) {
      int bytes=_w*_h*3;
      for(int i=0;i<bytes;) {
         // Camera and display buffers may start at different page offsets.
         int len=4096-((_input+i)&4095), room=4096-((_output+i)&4095);
         if(len>room) len=room;
         if(len>bytes-i) len=bytes-i;
         > DTYPE(UINT8)SCRATCH(0,len)[:] <= DTYPE(UINT8)MEM(_input)[i:i+len-1];
         > BARRIER;
         > DTYPE(UINT8)MEM(_output)[i:i+len-1] <= DTYPE(UINT8)SCRATCH(0,len)[:];
         > BARRIER;
         i+=len;
      }
      ztaJobDone(_req_id);
      return;
   }

   ztaInitPcore(zta_pcore_img);
   ztaInitStream(_equalize);
      
   req.input=_input;
   req.output=_output;
   req.w=_w;
   req.h=_h;
   req.src_channel_fmt=_src_channel_fmt;
   req.src_channel_color=_src_channel_color;
   req.dst_channel_fmt=_dst_channel_fmt;
   req.dst_channel_color=_dst_channel_color;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.x_off=_x_off;
   req.y_off=_y_off;
   req.dst_x=_dst_x;
   req.dst_y=_dst_y;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;
   req.equalize=_equalize;
   ztaDualHartExecute(copy,&req);
   ztaJobDone(_req_id);
}

// Copy 16x16 RGB tiles in arbitrary order from an atlas. This is a
// two-dimensional gather, with no arithmetic or program load on PCORE.
// At 125 MHz the old five-label preview spent about 5.2 ms in two
// video updates even after removing the full camera copy. Per-row
// memcpy on RV32 made 16 small copies per character per update.
//
// Submit one strided read per tile into [row][tile][byte], then drain
// a whole strip. A 16-tile batch uses 12288 bytes. The address list
// is consumed here by the submitter, so it may be local to the caller.
// Only the actual pixels must outlive submission. A partial batch has
// a smaller scratch pitch. Never write padding over the next pixel.
// Use the largest power of two dividing each base, pitch and 48-byte
// row. A tile or the destination may begin eight bytes before a page.
// Guard SRAM against earlier graph jobs, then fence gather and drain.
void kernel_rgb16_strip(unsigned int job,const unsigned int *tiles,int count,
                        int srcPitch,unsigned int dst,int dstPitch) {
   _Static_assert(16*16*48<=SRAM_SIZE,"RGB tiles exceed scratch memory");
   int mask=dst|dstPitch|48;
   int outSpan=mask&-mask;
   > BARRIER;
   for(int first=0;first<count;first+=16) {
      int n=count-first;
      if(n>16) n=16;
      for(int i=0;i<n;i++) {
         unsigned int src=tiles[first+i];
         int bits=src|srcPitch|48;
         int span=bits&-bits;
         > DTYPE(UINT8)SCRATCH(0,16,n,48)[:][i][:] <= DTYPE(UINT8)MEM(src,16,srcPitch/span,span)[:][0:48/span-1][:];
      }
      > BARRIER;
      > DTYPE(UINT8)MEM(dst,16,dstPitch/outSpan,outSpan)[:][0:n*48/outSpan-1][:] <= DTYPE(UINT8)SCRATCH(0,16,n,48)[:][:][:];
      > BARRIER;
      dst+=48*n;
   }
   ztaJobDone(job);
}

// YUYV conversion writes a tightly packed w by h crop at the output
// base. Use kernel_copy_exe for placement on a larger canvas.

void kernel_yuyv2rgb_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _spu,
   int _w,
   int _h,
   int _dst_channel_fmt,
   int _dst_channel_color,   
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h
) {
   RequestColor req;

   ztaInitPcore(zta_pcore_img);
   ztaInitStream(_spu);
      
   req.input=_input;
   req.output=_output;
   req.spu=_spu;
   req.w=_w;
   req.h=_h;
   req.dst_channel_fmt=_dst_channel_fmt;
   req.dst_channel_color=_dst_channel_color;
   req.src_w=_src_w;
   req.src_h=_src_h;
   req.x_off=_x_off;
   req.y_off=_y_off;
   req.dst_x=_dst_x;
   req.dst_y=_dst_y;
   req.dst_w=_dst_w;
   req.dst_h=_dst_h;
   
   ztaDualHartExecute(yuyv2rgb,&req);
      
   ztaJobDone(_req_id);
}
