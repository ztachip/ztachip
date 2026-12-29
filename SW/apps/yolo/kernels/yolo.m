// SPDX-License-Identifier: Apache-2.0
#include "../../../base/ztalib.h"
#include "yolo.h"
#include "yolo.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[NUM_PCORE][NUM_THREAD_PER_CORE][VECTOR_WIDTH];
    int16_t scaled[NUM_PCORE][NUM_THREAD_PER_CORE][VECTOR_WIDTH];
    float scale[NUM_PCORE][VECTOR_WIDTH];
    float bias[NUM_PCORE][VECTOR_WIDTH];
} YoloScratch;
// From the repository root run make build TARGET=fpga TEST_KERNEL=yolo.
// SW/makefile.kernels turns yolo.m and yolo.p into .m.c, .m.h and .p.img.
// Edit this schedule and the PCORE source. Regenerate all three outputs.
// Gen1 has 16 KiB of SCRATCH per hart. With two pixels per thread, 1024
// outputs x (4 dot + 4 scale + 4 bias + 2 result) bytes use 14336 bytes.
typedef struct {
    int32_t dot[2*NUM_PCORE*16*8];
    float coeff[4*NUM_PCORE*16*8];
    int16_t scaled[2*NUM_PCORE*16*8];
} SpatialScratch;

_Static_assert(sizeof(SpatialScratch)<=SRAM_SIZE/2,"3x3 scratch exceeds one hart");
_Static_assert(sizeof(zta_pcore_img)<=8192,"convolution program must fit two pages");

// Gen1 320, 28 spatial layers took 154854 us over 54 calls.
// REMAP converts the scaled value through the SPU during the NHWC store.
// The two RGB sums are in successive rows. All other pairs are neighbors
// in the same row. Preserve that distinction in the scatter loop order.
// A 3x10 tile uses 15 threads. Storing the sixteenth overwrites a neighbor.
// Keep this store out of TCM to leave room for the more frequent MAC loop.
static __attribute__((noinline)) void storeSpatial(uint32_t output,int out,int co,int prevRow,
        int prevCol,int rows,int cols,int c,int n,int repeat,int multi,int nc,int threads,int rgb,int end) {
    if(rgb) {
        > DTYPE(INT8)MEM(output,end,out,co)[prevRow:prevRow+rows-1][prevCol:prevCol+cols-1][c:c+n-1] <=
        > REMAP(0) DTYPE(INT8) FOR(A=0:1) FOR(P=0:repeat-1) FOR(T=0:15) FOR(J=0:nc-1) FOR(L=0:7)
        > PCORE(nc,repeat)[J][P].THREAD[T].yconv::x[A][L];
    } else {
        > DTYPE(INT8)MEM(output,out,out,co)[prevRow:prevRow+rows-1][prevCol:prevCol+cols-1][c:c+n-1] <=
        > REMAP(0) DTYPE(INT8) FOR(P=0:repeat-1) FOR(T=0:threads-1) FOR(A=0:multi-1) FOR(J=0:nc-1) FOR(L=0:7)
        > PCORE(nc,repeat)[J][P].THREAD[T].yconv::x[A][L];
    }
}

// Gen1 320 board total for RGB layer 000, 4 calls, 7676 us.
// Reuse the common row between two stride-two windows. Form the B0/B1 pairs during
// the load so DDR can keep ordinary three-channel pixels.
static __attribute__((noinline)) void loadRGB(uint32_t input,int h,int y0,int col,int cols,int nc,int repeat,int zero) {
    // Two stride-two windows share the middle row of this five-row strip.
    // Each 6-byte pair [R0 G0] [B0 R1] [G1 B1] fits a four-word read.
    // MCORE pads the last word. Two such reads fill a single PCORE vector.
    for(int t=0;t<2;t++) {
        int pair=col+t-1;
        > DTYPE(INT16) FOR(J=0:4) PCORE(nc,repeat)[*][:].THREAD[:].yconv::x(5,2,4)[J][t][:] <=
        > PAD(zero) DTYPE(INT16)MEM(input,h,h>>1,3)[y0:y0+4][pair:pair+cols-1][0:3];
    }
}

typedef struct {
    const YoloConv *p;
    const int8_t *src;
    int8_t *dst;
    int first,end,out,tile,rows,cols,multi,krn,repeat;
} SpatialJob;

// Gen1 320, 28 spatial layers took 154854 us. Dual-hart Verilator
// replay saved 22.312 ms. TCM avoids competing with tensor reads for DDR.
// While the FPU scales tile i-1, accumulate i in PCORE. A second full
// SCRATCH buffer would not fit. Consume i-1 before exporting the new sum.
static __attribute__((noinline,section(".tcm_text"),optimize("Os")))
void spatialLoop(const SpatialJob *job,int pid,int first,int end,int start,int dc) {
    const YoloConv *p=job->p;
    const int8_t *src=job->src;
    int8_t *dst=job->dst;
    const int out=job->out,tile=job->tile,rows=job->rows,cols=job->cols;
    const int multi=job->multi,krn=job->krn,repeat=job->repeat;
    // On a 10-wide map only 15 threads transfer data for the 3x10 tile.
    // Keep the full internal vector stride for PACK32 and the FPU.
    const int threads=cols==10 ? 15 : 16;
    const int h=p->size,ci=p->ci>>1,co=p->co,st=p->stride;
    // PAD writes 16 bits. A zero point of -115 must fill both bytes as 0x8D8D.
    const int zero=(uint8_t)p->zero*0x101;
    const int rgb=p->ci==3, blocks=ci/tile, keep=p->ci==16;
    // All lengths below are in INT16 words. RGB keeps two pairs per tap.
    // One load per output group holds all nine RGB or 16-channel taps.
    // Wider filters stream in blocks, shared across 32 pixels when paired.
    const int taps=rgb||keep?9:1, span=rgb?16:tile*8, parts=rgb||keep?1:9*blocks;

    const uint32_t input=(uint32_t)src, output=(uint32_t)dst, weights=(uint32_t)p->weight;
    // Each hart has private PCORE registers and its own half of SCRATCH.
    SpatialScratch *s=(SpatialScratch *)(pid*(SRAM_SIZE/2));
    for(int c=start;c<co;c+=dc) {
        int nc=(co-c)>>3;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        int cores=nc*repeat;
        int n=nc*8, count=cores*128*multi;
        // nc groups compute distinct channels. With 16 outputs on Gen1
        // each group broadcasts its filter to two cores covering different
        // pixels. For wider outputs all four cores share the input instead.
        > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[0:span*taps/8-1][:];
        > $ws := DTYPE(INT16)MEM(weights,co/8,parts,taps,tile*8)[c/8:c/8+nc-1][$][:][0:span-1];
        > $xd := DTYPE(INT16)PCORE(nc,repeat)[*][:].THREAD[0:threads-1].yconv::x[0:tile*multi/8-1][:];
        > $scd := DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[0:1][:];
        > $scs := DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
        > $bid := DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[2:3][:];
        > $bis := DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
        // Both harts build private := templates before hart 0 uploads the
        // shared program and table. This avoids a pause between early commands.
        if(c==start) { ztaTaskYield(); }
        if(!c && !pid) {
            ztaInitPcore(zta_pcore_img);
            ztaInitStream((uint32_t)p->spu);
        }
        > $scd <= $scs;
        > $bid <= $bis;
        > EXE_LOCKSTEP(yconv::expand,cores);
        > $wd <= $ws[0];
        ztaTaskYield();
        // Gather scale then bias in core, thread, pixel, lane order.
        > DTYPE(INT16)SCRATCH((uint32_t)s->coeff,4*count)[:] <=
        > DTYPE(INT16) FOR(A=0:1) PCORE(cores)[:].THREAD[:].yconv::x(2,4,8)[A][0:2*multi-1][:];
        // Finish reading x before the first activation can overwrite it.
        > BARRIER;
        float *bias=s->coeff+count;
        int row=first,col=0,prevRow=-1,prevCol=0;
        for(;;) {
            if(row<end) {
                int y0=row*st-1, x0=col*st-1;
                > EXE_LOCKSTEP(yconv::clearSpatial,cores);
                if(rgb) {
                    loadRGB(input,h,y0,col,cols,nc,repeat,zero);
                    > EXE_LOCKSTEP(yconv::rgb,cores);
                    ztaTaskYield();
                } else {
                    // The first filter block was queued just after expand.
                    int part=0;
                    for(int ky=0;ky<3;ky++) for(int kx=0;kx<3;kx++) {
                        int y=y0+ky, x=x0+kx;
                        for(int ic=0;ic<ci;ic+=tile,part++) {
                            if(!keep && (part || prevRow>=0)) {
                                > $wd <= $ws[part];
                            }
                            > $xd <= PAD(zero) DTYPE(INT16)MEM(input,h,h,ci)[y:st:y+(rows-1)*st][x:st:x+(cols-1)*st][ic:ic+tile-1];
                            > EXE_LOCKSTEP(krn,cores);
                            // Yield frees the issue path for the other hart while this MAC runs.
                            ztaTaskYield();
                        }
                    }
                }
            }
            // Keep tile i in the accumulators until writeback releases x.
            // On the final pass there is no new MAC, but the last store is still due.
            if(prevRow>=0) {
                > DTYPE(INT16)PCORE(cores)[:].THREAD[:].yconv::x[0:multi-1][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
                > BARRIER;
                storeSpatial(output,out,co,prevRow,prevCol,rows,cols,c,n,repeat,multi,nc,threads,rgb,end);
            }
            if(row>=end) break;
            > EXE_LOCKSTEP(yconv::finishSpatial,cores);
            > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*cores,128,2)[:][:][:] <=
            > PACK32 DTYPE(INT16)PCORE(cores)[:].THREAD[:].yconv::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
            // Run one vector operation while the next tile accumulates.
            > FPU.V.MAC(N=count,y=(int16 *)s->scaled,A=(float *)bias,x1=(int32 *)s->dot,x2=(float *)s->coeff);
            ztaTaskYield();
            prevRow=row;
            prevCol=col;
            col+=cols;
            if(col>=out) {
                col=0;
                row+=rows;
            }
        }
    }
}

// Gen1 320 layer 107, 40x40x64 to 40x40x64, 15993 us over 16+16+8 rows.
// Hart 0 owns channels 0..31 and hart 1 owns 32..63 in every slice.
// For an odd group count split on whole tile rows to avoid overlapping stores.
static void conv3x3(void *data,int pid) {
    const SpatialJob *job=(const SpatialJob *)data;
    int first=job->first,end=job->end,rows=job->rows,co=job->p->co;
    int dc=NUM_PCORE*8;
    int start=0;
    // Alternate whole output groups when possible. For a single group
    // or an odd group count split on a tile-row boundary instead.
    if(co%(2*NUM_PCORE*8)==0) {
        start=pid*dc;
        dc*=2;
    } else {
        int mid=first+((end-first+2*rows-1)/(2*rows))*rows;
        if(pid) first=mid;
        else if(mid<end) end=mid;
        if(first>=end) return;
    }
    spatialLoop(job,pid,first,end,start,dc);
}

// Gen1 320, all 82 convolutions took 250570 us including transfers.
// models/quant.py packs the weights offline. Keep the fast-path predicates in
// yolo.h consistent with dense_pairs and pointwise_packed. Selecting the wrong
// layout swaps taps silently. Each path fences all writes and signals one job.
void kernel_yolo_conv(uint32_t job, const YoloConv *p, const int8_t *src,
                      int8_t *dst, int first, int end) {
    const int h=p->size, ci=p->ci, co=p->co, k=p->k, st=p->stride;
    const int out=h/st, pitch=p->depthwise?1:((ci+15)&~15);
    const int span=k*k*pitch, zero=p->zero;
    const uint32_t input=(uint32_t)src, weights=(uint32_t)p->weight;
    const uint32_t output=(uint32_t)dst;
    // A pointwise filter has no horizontal halo. Let the last lanes of a
    // tile continue on the next line, still clipping at the slice boundary.
    const int flat=(k==1 && st==1 && !p->depthwise);
    const int hIn=flat?1:h, wIn=flat?h*h:h;
    const int hOut=flat?1:out, wOut=flat?end*out:out;
    const int row0=flat?0:first, rowEnd=flat?1:end, col0=flat?first*out:0;
    YoloScratch *s=(YoloScratch *)0;
    if(NUM_THREAD_PER_CORE==16 && yoloUsePointwise(ci,k,st,p->depthwise)) {
        yoloPointwise(p,src,dst,first,end);
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    if(yoloPacked3x3(p)) {
        int square=yoloUse4x4(out,ci,co,k,0) && (end-first)%4==0;
        // Pair 4x4 tiles horizontally at width 40 or vertically at width 20.
        // Width 10 uses three 3x10 tiles and one separate row. This limits
        // invalid work at the right edge. The tile size counts pixels, not MACs.
        const int tile=ci%64==0?32:ci%32==0?16:8;
        const int band=end-first;
        const int repeat=NUM_PCORE==4 && co==16 &&
            (ci==3 ? out%32==0 : band%2==0 && out%16==0) ? 2 : 1;
        const int pairable=square ? (out%8==0 || band%8==0) : band%2==0;
        // With 16 outputs two pairs of cores split the pixels. Each pair
        // can also run two sums when the band covers four complete rows.
        const int narrow=out==10 && band%3==0 && ci%32==0 && co%32==0;
        const int paired=(repeat==1 || band%4==0) && (ci==16 || ci%32==0) && pairable;
        const int multi=(ci==3 || narrow || paired) ? 2 : 1;
        const int cols=narrow ? 10 : square ? (out%8==0 ? 8 : 4) : (ci==3 ? repeat*16 : 16);
        const int rows=16*repeat*multi/cols;
        int krn;
        if(multi==2)
            krn=tile==32 ? $yconv::pair64 : (tile==16 ? $yconv::pair32 : $yconv::pair16);
        else if(tile==8)
            krn=ci==16 ? $yconv::dense16 : $yconv::stream16;
        else
            krn=tile==32 ? $yconv::dense64 : $yconv::dense32;
        SpatialJob job3={p,src,dst,first,end,out,tile,rows,cols,multi,krn,repeat};
        ztaDualHartExecute(conv3x3,&job3);
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    if(NUM_THREAD_PER_CORE==16 && yoloUseDepthwise(k,st,p->depthwise)) {
        if(first<end) {
            // On Gen1 the packed 4x4 path wins for full groups of 64
            // channels at these sizes. Keep the 80-channel tail and
            // 7x7 filter on the larger spatial tiles.
            if(k==3 && co%64==0 && (out==20 || (out==10 && st==2)))
                yoloPackedDepthwise(p,src,dst,first,end);
            else
                yoloDepthwise(p,src,dst,first,end);
        }
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)p->spu);
    for(int c=0;c<co;c+=NUM_PCORE*8) {
        int nc=(co-c)/8;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        int n=nc*8;
        // Do not cross a page on the 80-channel heads. A group is still
        // at least a full PCORE vector, even on the last set of cores.
        int width=(co|n)&-(co|n);
        int start=c/width, stop=(c+n)/width-1;
        > DTYPE(INT16)SCRATCH((uint32_t)s->scale,2*n)[:] <= DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
        > DTYPE(INT16)SCRATCH((uint32_t)s->bias,2*n)[:] <= DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
        for(int row=row0;row<rowEnd;row++) {
            for(int col=col0;col<wOut;col+=NUM_THREAD_PER_CORE) {
                > EXE_LOCKSTEP(yconv::clear,nc);
                int t=0;
                for(int ky=0;ky<k;ky++) for(int kx=0;kx<k;kx++,t++) {
                    int y=row*st+ky-k/2, x=col*st+kx-k/2;
                    int last=x+st*(NUM_THREAD_PER_CORE-1);
                    if(p->depthwise) {
                        > DTYPE(INT8)PCORE(nc)[:].yconv::w[0][:] <= DTYPE(INT8)MEM(weights,co/8,span,8)[c/8:c/8+nc-1][t][:];
                        > FOR(T=0:NUM_THREAD_PER_CORE-1) FOR(J=0:nc-1) FOR(L=0:7)
                        > DTYPE(INT8)PCORE(nc)[J].THREAD[T].yconv::x[0][L] <=
                        > PAD(zero) DTYPE(INT8)MEM(input,h,h,ci/width,width)[y][x:st:last][start:stop][:];
                        > EXE_LOCKSTEP(yconv::depth,nc);
                    } else {
                        for(int ic=0;ic<ci;ic+=8) {
                            int off=(t*pitch+ic)*8;
                            > DTYPE(INT8)PCORE(nc)[:].yconv::w[0:7][:] <= DTYPE(INT8)MEM(weights,co/8,span*8)[c/8:c/8+nc-1][off:off+63];
                            > DTYPE(INT8)PCORE(nc)[*].THREAD[:].yconv::x[0][:] <=
                            > PAD(zero) DTYPE(INT8)MEM(input,hIn,wIn,ci)[y][x:st:last][ic:ic+7];
                            > EXE_LOCKSTEP(yconv::plain8,nc);
                        }
                    }
                }
                > EXE_LOCKSTEP(yconv::finish,nc);
                > DTYPE(INT16)SCRATCH((uint32_t)s->dot,nc,NUM_THREAD_PER_CORE*8,2)[:][:][:] <=
                > PACK32 DTYPE(INT16)PCORE(nc)[:].THREAD[:].yconv::x(2,VECTOR_WIDTH)[:][:];
                // Reuse each FP32 scale/bias vector for all pixels in its core.
                for(int j=0;j<nc;j++) {
                    > FPU.V.MAC(N=8,R=NUM_THREAD_PER_CORE-1,y=(int16 *)s->scaled[j]:16,A=(float *)s->bias[j],x1=(int32 *)s->dot[j]:32,x2=(float *)s->scale[j]);
                }
                > BARRIER;
                // REMAP reads PCORE. Complete both the FPU write to scratch
                // and the reload before issuing the outgoing transfer.
                > DTYPE(INT16)PCORE(nc)[:].THREAD[:].yconv::x[0][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,nc*NUM_THREAD_PER_CORE*8)[:];
                > BARRIER;
                > DTYPE(INT8)MEM(output,hOut,wOut,co/width,width)[row][col:col+NUM_THREAD_PER_CORE-1][start:stop][:] <=
                > REMAP(0) DTYPE(INT8) FOR(T=0:NUM_THREAD_PER_CORE-1) FOR(J=0:nc-1) FOR(L=0:7)
                > PCORE(nc)[J].THREAD[T].yconv::x[0][L];
            }
        }
    }
    > BARRIER;
    ztaJobDone(job);
}

#include "move.h"
#include "../../color/kernels/color.h"

// Gen1 320 camera pack took 1585 us. Earlier CPU packing took 182753 us.
// Reuse the color kernel to interleave RGB and subtract 128 through its
// SPU table in one store. This saves another trip through external memory.
// Here 256 is a transfer width in pixels. Each supported image area is a
// multiple of 256. Handle the remainder before adding any other sizes.
void kernel_yolo_pack(uint32_t job,const uint8_t *src,int8_t *dst,int pixels,const int16_t *stream) {
    int w=256, h=pixels/256;
    kernel_copy_exe(job,(uint32_t)src,(uint32_t)dst,w,h,kChannelFmtSplit,kChannelColorRGB,
                    kChannelFmtInterleave,kChannelColorRGB,w,h,0,0,0,0,w,h,(uint32_t)stream);
}

// Gen1 320 totals in us. Concat 5191, split 2181, value extraction 64.
// A route describes a run of channels in every pixel. Emit each run straight
// into its final output position. Identical quantizers take the wider SCRATCH
// path. When scales differ, route.h supplies two SPU maps. The first places
// even and odd bytes at a segment start and midpoint. The second gives the
// exact two results, trading a narrower PCORE port for no scalar requantization.
void kernel_yolo_move(uint32_t job,const YoloRoute *p,int count,int pixels,int pitch,int8_t *dst) {
    int col=0;
    uint32_t out=(uint32_t)dst;
    for(int j=0;j<count;j++) {
        int inPitch=p[j].pitch, width=p[j].width, first=p[j].offset;
        // The low bit of the combined pitches, offsets and width selects
        // the largest common power-of-two span. A 128-channel branch at
        // offset 0 into 192 channels needs 64-byte spans, four AXI beats each.
        int alignment=inPitch|pitch|width|first|col;
        int span=alignment & -alignment;
        int begin=first/span, dest=col/span, parts=width/span;
        int block=(p[j].stream?1024:4096)/width;
        uint32_t in=(uint32_t)p[j].src;
        if(p[j].stream) ztaInitStream((uint32_t)p[j].stream);
        for(int k=0;k<pixels;k+=block) {
            int n=pixels-k<block?pixels-k:block, len=n*width;
            if(p[j].stream) {
                // SPU remaps need the 8-lane PCORE port on both transfers.
                > REMAP(0) DTYPE(INT8)PCORE(NUM_PCORE)[0].ymove::buf[0:len-1] <= DTYPE(INT8)MEM(in,pixels,inPitch/span,span)[k:k+n-1][begin:begin+parts-1][:];
                > BARRIER;
                > DTYPE(INT8)MEM(out,pixels,pitch/span,span)[k:k+n-1][dest:dest+parts-1][:] <= REMAP(1) DTYPE(INT8)PCORE(NUM_PCORE)[0].ymove::buf[0:len-1];
            } else {
                // For identical quantization use all 16 bytes via SCRATCH.
                > DTYPE(INT8)SCRATCH(0,len)[:] <= DTYPE(INT8)MEM(in,pixels,inPitch/span,span)[k:k+n-1][begin:begin+parts-1][:];
                > BARRIER;
                > DTYPE(INT8)MEM(out,pixels,pitch/span,span)[k:k+n-1][dest:dest+parts-1][:] <= DTYPE(INT8)SCRATCH(0,len)[:];
            }
            > BARRIER;
        }
        col+=width;
    }
    ztaJobDone(job);
}

// Gen1 320, both 2x upsample layers took 461 us.
// Read a block once and scatter to the four output parities. This saves
// three input reads per pixel. Keep the staging area live until all four
// stores finish, including the short block at the right edge.
void kernel_yolo_up(uint32_t job,const YoloRoute *p,int rows,int cols,int8_t *dst) {
    int width=p->width, block=(p->stream?1024:4096)/width;
    uint32_t in=(uint32_t)p->src, out=(uint32_t)dst;
    if(p->stream) ztaInitStream((uint32_t)p->stream);
    for(int y=0;y<rows;y++) for(int x=0;x<cols;x+=block) {
        int n=cols-x<block?cols-x:block, len=n*width;
        if(p->stream) {
            > REMAP(0) DTYPE(INT8)PCORE(NUM_PCORE)[0].ymove::buf[0:len-1] <= DTYPE(INT8)MEM(in,rows,cols,width)[y][x:x+n-1][:];
        } else {
            > DTYPE(INT8)SCRATCH(0,len)[:] <= DTYPE(INT8)MEM(in,rows,cols,width)[y][x:x+n-1][:];
        }
        > BARRIER;
        for(int v=0;v<2;v++) for(int u=0;u<2;u++) {
            if(p->stream) {
                > DTYPE(INT8)MEM(out,2*rows,2*cols,width)[2*y+v][2*x+u:2:2*(x+n-1)+u][:] <= REMAP(1) DTYPE(INT8)PCORE(NUM_PCORE)[0].ymove::buf[0:len-1];
            } else {
                > DTYPE(INT8)MEM(out,2*rows,2*cols,width)[2*y+v][2*x+u:2:2*(x+n-1)+u][:] <= DTYPE(INT8)SCRATCH(0,len)[:];
            }
        }
        > BARRIER;
    }
    ztaJobDone(job);
}

// Gen1 320 board total for 10 residual adds, 2654 us.
// Broadcast the fixed-point factors once. Keep both products in the same accumulator
// so the SPU only needs to saturate the final result.
void kernel_yolo_add(uint32_t job,const YoloAdd *p,const int16_t *clip,int count,const int8_t *a,const int8_t *b,int8_t *dst) {
    int block=NUM_THREAD_PER_CORE*VECTOR_WIDTH;
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)clip);
    > DTYPE(INT16)PCORE(NUM_PCORE)[*].yadd::coeff[:] <= DTYPE(INT16)MEM((uint32_t)p,8)[:];
    for(int i=0;i<count;i+=NUM_PCORE*block) {
        int np=(count-i+block-1)/block;
        if(np>NUM_PCORE) np=NUM_PCORE;
        int last=i+np*block-1;
        > DTYPE(INT8)PCORE(np)[:].THREAD[:].yadd::a[:] <= DTYPE(INT8)MEM((uint32_t)a,count)[i:last];
        > DTYPE(INT8)PCORE(np)[:].THREAD[:].yadd::b[:] <= DTYPE(INT8)MEM((uint32_t)b,count)[i:last];
        > EXE_LOCKSTEP(yadd::run,np);
        > DTYPE(INT8)MEM((uint32_t)dst,count)[i:last] <= REMAP(0) DTYPE(INT8)PCORE(np)[:].THREAD[:].yadd::z[:];
    }
    > BARRIER;
    ztaJobDone(job);
}

// Gen1 320, the three 5x5 max pools took 911 us. SPPF has 128 channels.
// Two five-sample passes replace 25 window visits per output. The extra
// intermediate fits in the attention workspace because the uses are disjoint.
// Pad with -128 so an all-negative window stays negative. Convert to the
// output quantizer on the final pass to avoid rounding an intermediate.
void kernel_yolo_pool(uint32_t job,int side,const int8_t *src,int8_t *tmp,int8_t *dst,const int16_t *stream) {
    ztaInitPcore(zta_pcore_img);
    if(stream) ztaInitStream((uint32_t)stream);
    for(int pass=0;pass<2;pass++) {
        uint32_t in=(uint32_t)(pass?tmp:src), out=(uint32_t)(pass?dst:tmp);
        int lut=(pass&&stream)?0:-1, map=(pass&&stream)?1:-1;
        for(int y=0;y<side;y++) for(int x=0;x<side;x+=NUM_PCORE) {
            int np=side-x<NUM_PCORE?side-x:NUM_PCORE;
            for(int k=0;k<5;k++) {
                int r=pass?y+k-2:y, c=pass?x:x+k-2;
                > REMAP(lut) DTYPE(INT8)PCORE(np)[:].THREAD[:].ypool::v[k][:] <= PAD(-128) DTYPE(INT8)MEM(in,side,side,128)[r][c:c+np-1][:];
            }
            > EXE_LOCKSTEP(ypool::max5,np);
            > DTYPE(INT8)MEM(out,side,side,128)[y][x:x+np-1][:] <= REMAP(map) DTYPE(INT8)PCORE(np)[:].THREAD[:].ypool::v[0][:];
        }
        > BARRIER;
    }
    ztaJobDone(job);
}

// Gen1 320, class scan and CPU box decoding together took 2184 us.
// Reduce each group of 64 scores to eight maxima. A group can cross the
// 80-class pixel boundary. Only reject a group if all maxima fail. Rescan
// surviving scores in the original order so ties retain their coordinates.
void kernel_yolo_max(uint32_t job,const int8_t *src,int8_t *maxima,int bytes) {
    int block=NUM_THREAD_PER_CORE*VECTOR_WIDTH;
    ztaInitPcore(zta_pcore_img);
    for(int i=0;i<bytes;i+=NUM_PCORE*block*8) {
        int np=(bytes-i+block*8-1)/(block*8);
        if(np>NUM_PCORE) np=NUM_PCORE;
        > DTYPE(INT8)PCORE(np)[:].THREAD[:].yscan::v[:][:] <= PAD(-128) DTYPE(INT8)MEM((uint32_t)src,bytes)[i:i+np*block*8-1];
        > EXE_LOCKSTEP(yscan::max8,np);
        > DTYPE(INT8)MEM((uint32_t)maxima,(bytes+7)/8)[i/8:i/8+np*block-1] <= DTYPE(INT8)PCORE(np)[:].THREAD[:].yscan::v[0][:];
    }
    > BARRIER;
    ztaJobDone(job);
}

// The FPU multiplier takes INT32. Export the sign-extended bytes in the
// same low/high order used by convolution accumulators and center in FP32.
// BF16 fallback for 8x8 and 20x20 grids. The 320 detector bypasses this conversion
// and keeps Q, K and V in signed bytes.
void kernel_yolo_qkv(const int8_t *src,int count,int padded,int head,int zero,uint16_t *out) {
    float offset=(float)(-zero);
    ztaInitPcore(zta_pcore_img);
    for(int i=0;i<padded;i+=NUM_PCORE) {
        int first=head*128, np=padded-i;
        if(np>NUM_PCORE) np=NUM_PCORE;
        int n=np*128;
        > DTYPE(INT8)PCORE(np)[:].THREAD[:].yqkv::v[0][:] <= PAD(zero) DTYPE(INT8)MEM((uint32_t)src,count,256)[i:i+np-1][first:first+127];
        > EXE_LOCKSTEP(yqkv::extend,np);
        > DTYPE(INT16)SCRATCH(0,n,2)[:][:] <= PACK32 DTYPE(INT16)PCORE(np)[:].THREAD[:].yqkv::v(2,VECTOR_WIDTH)[:][:];
        > FPU.V.MAC(N=n,y=(bfloat *)4096,A=(float)offset,x1=(int32 *)0);
        > BARRIER;
        > DTYPE(INT16)MEM((uint32_t)out)[128*i:128*i+n-1] <= DTYPE(INT16)SCRATCH(4096,n)[:];
    }
    > BARRIER;
}

// Fallback only. Convert the BF16 weighted values to final INT8 once, preserving the
// tie rule of the scalar reference.
void kernel_yolo_result(const uint16_t *src,int rows,float ratio,int zero,const int16_t *clip,int8_t *dst) {
    int block=NUM_THREAD_PER_CORE*VECTOR_WIDTH;
    float scale=ratio*2;
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)clip);
    > DTYPE(INT16)PCORE(NUM_PCORE)[*].yround::zero <= INT16(zero);
    for(int i=0;i<rows;i+=NUM_PCORE*2) {
        int np=(rows-i)/2;
        if(np>NUM_PCORE) np=NUM_PCORE;
        int n=np*block;
        > DTYPE(INT16)SCRATCH(0,n)[:] <= DTYPE(INT16)MEM((uint32_t)src)[i*64:i*64+n-1];
        > BARRIER;
        > FPU.V.MAC(N=n,y=(int16 *)2048,x1=(bfloat *)0,c=(float)scale);
        > BARRIER;
        > DTYPE(INT16)PCORE(np)[:].THREAD[:].yround::v[:] <= DTYPE(INT16)SCRATCH(2048,n)[:];
        > BARRIER;
        > EXE_LOCKSTEP(yround::run,np);
        > DTYPE(INT8)MEM((uint32_t)dst,rows,128)[i:i+np*2-1][0:63] <= REMAP(0) DTYPE(INT8)PCORE(np)[:].THREAD[:].yround::v[:];
    }
    > BARRIER;
}
