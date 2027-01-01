// SPDX-License-Identifier: Apache-2.0
// Gen1 convolution dispatcher and spatial schedule. Read cnn.h for the
// layout predicates and cnn.p for register lifetimes. The converter has
// already packed the filters and folded the input zero point into bias.
// Select by shape and layout. Never select a kernel by model or layer ID.
//
// kernel_cnn_conv owns output rows [first,end). It delegates 1x1 vectors
// to channel.m, pointwise images to point.m and depthwise filters to
// cnn_dw.m or cnn_dwp.m. The helper returns before the common barrier and
// job indication. A camera slice can end in the middle of a physical tile.
// Clip writes to the slice even when unused lanes compute valid numbers.
//
// Packed dense 3x3 convolutions use the lane SPUs. PACK32 places INT32
// sums in the same order as the expanded FP32 scales and biases. The
// FPU computes dot*scale+bias, looks up the activation once and writes
// signed bytes. Store those bytes straight from SCRATCH in NHWC order.
// The unpaired fallback below still uses its PCORE table and INT16 path.
//
// A single curve covers all output channels for the detector, including
// its RGB input. A four-curve RGB stem instead uses mapRgbTile to launch
// four groups in one DP entry. Both stems produce two rows per thread.
// Input normalization in channel.m uses separate PCORE maps.
//
// The steady state overlaps work on the next tile with storing the last.
// Keep the final store-only iteration, including for a one-tile slice.
// The mixed FPU tests at the end also exercise the ordinary bypass.

#include "../../../base/ztalib.h"
#include "cnn.h"
#include "cnn.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[NUM_PCORE][NUM_THREAD_PER_CORE][VECTOR_WIDTH];
    int16_t scaled[NUM_PCORE][NUM_THREAD_PER_CORE][VECTOR_WIDTH];
    float scale[NUM_PCORE][VECTOR_WIDTH];
    float bias[NUM_PCORE][VECTOR_WIDTH];
} CnnScratch;
// From the repository root run make build TARGET=fpga TEST_KERNEL=cnn.
// SW/makefile.kernels turns cnn.m and cnn.p into .m.c, .m.h and .p.img.
// Edit this schedule and the PCORE source. Regenerate all three outputs.
// Gen1 has 16 KiB of SCRATCH per hart. With two pixels per thread, 1024
// outputs need 12 KiB for dots and coefficients. The last 2 KiB first
// stage up to four maps and then hold up to 1 KiB of mapped bytes.
typedef struct {
    // Up to 8 core/pixel pairs per HART. On an eight-core array
    // keep two sums for groups of at most four cores, including the
    // replicated RGB stem. Wider groups compute one sum on each of
    // eight cores. Never double both dimensions in a 16 KiB half.
    int32_t dot[8*16*8];
    float coeff[2*8*16*8];
    int8_t scaled[2048];
} SpatialScratch;

_Static_assert(sizeof(SpatialScratch)<=SRAM_SIZE/2,"3x3 scratch exceeds one hart");
// Fusing the RGB prologue and export takes this image just over 8 KiB.
// Use the same 16 KiB instruction RAM bound as point.m. PROG loads only
// the instruction bytes described in the image header.
_Static_assert(sizeof(zta_pcore_img)<=16384,"convolution program must fit PCORE instruction RAM");

// PACK32 and the two expanded coefficient planes use the same
// [group][replica][thread][row][lane] order. For four 4-channel groups,
// split each eight-lane vector at lane 4 and preserve the pixel stride.
// R counts extra rows. All four commands share the final DP launch.
// Gen1 camera replay, 224 RGB stem with 228 batches, 351030 to 270821 clocks.
static __attribute__((noinline)) void mapRgbTile(SpatialScratch *s, int count,int repeat) {
    int8_t *q=(int8_t *)s->scaled;
    int32_t *d=s->dot;
    float *k=s->coeff,*b=k+count;
    const int rows=repeat*16*2;
    const int g=rows*8;
    // The model loader checks ci=3, co=16 and exactly four curves.
    // The first two commands cover group zero. The next two start at
    // element g. Casts in FPU syntax select operand format, so d, k, b
    // must be real 32-bit pointers for these element offsets to scale.
    > REMAP(0) FPU.V.MAC(N=4,R=rows-1,y=(int8 *)q:8,A=(float *)b:32,x1=(int32 *)d:32,x2=(float *)k:32),
    > REMAP(1) FPU.V.MAC(N=4,R=rows-1,y=(int8 *)q+4:8,A=(float *)b+4:32,x1=(int32 *)d+4:32,x2=(float *)k+4:32),
    > REMAP(2) FPU.V.MAC(N=4,R=rows-1,y=(int8 *)q+g:8,A=(float *)b+g:32,x1=(int32 *)d+g:32,x2=(float *)k+g:32),
    > REMAP(3) FPU.V.MAC(N=4,R=rows-1,y=(int8 *)q+g+4:8,A=(float *)b+g+4:32,x1=(int32 *)d+g+4:32,x2=(float *)k+g+4:32);
}

// Gen1 320 board total for RGB layer 000, 4 calls, 7676 us.
// Two stride-two windows share the middle row of this five-row strip.
// A pair is [R0 G0] [B0 R1] [G1 B1]. The left halo needs only
// words 1 and 2 of the preceding pair. Keep them as single-word
// reads. A burst starting at a multiple of six can straddle a 4 KiB
// AXI page (observed at byte 4092 in the 224x224 replay). The center
// and right pixels start on a tile boundary. Read complete aligned
// 16-byte spans there and scatter three words to each thread. This
// saves most of the repeated reads of the same beat. yconv::rgb skips
// the unfilled slots 0, 3 and 7. Keep the two-byte PAD value intact.
static __attribute__((noinline)) void loadRGB(uint32_t input,int h,int y0,int col,int cols,int nc,int repeat,int zero) {
    > DTYPE(INT16) FOR(J=0:4) PCORE(nc,repeat)[*][:].THREAD[:].yconv::x[J][1:2] <=
    > PAD(zero) DTYPE(INT16)MEM(input,h,h>>1,3,1)[y0:y0+4][col-1:col+cols-2][1:2][:];
    // A standalone 36-wide crop has a 108-byte row. Keep exact
    // halfword strides there. Model inputs are multiples of 16.
    int span=(h%16==0)?8:1;
    > DTYPE(INT16) FOR(J=0:4) PCORE(nc,repeat)[*][:].THREAD[:].yconv::x[J][4:6] <=
    > PAD(zero) DTYPE(INT16)MEM(input,h,3*h/2/span,span)[y0:y0+4][3*col/span:3*(col+cols)/span-1][:];
}

typedef struct {
    const CnnConv *p;
    const int8_t *src;
    int8_t *dst;
    int first,end,out,tile,rows,cols,multi,krn,repeat;
#if NUM_PCORE > 4
    int group;
#endif
} SpatialJob;

// Scale and bias are used once per output group. Keep these direct
// transfers out of the 16 KiB TCM loop and reserve its reusable
// descriptors for weights, input and mapped output. The PCORE load
// broadcasts both halves of each FP32 parameter to every replica.
static __attribute__((noinline)) void loadSpatialParams(const CnnConv *p,int c,int n,int nc,int repeat) {
    int co=p->co;
    > DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[0:1][:] <=
    > DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
    > DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[2:3][:] <=
    > DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
}

// Gen1 320, 28 spatial layers took 154854 us. Dual-hart Verilator
// replay saved 22.312 ms. TCM avoids competing with tensor reads for DDR.
// While the FPU scales tile i-1, accumulate i in PCORE. A second full
// SCRATCH buffer would not fit. Store i-1 before reusing its mapped bytes.
static __attribute__((noinline,section(".tcm_text"),optimize("Os")))
void spatialLoop(const SpatialJob *job,int pid,int first,int end,int start,int dc) {
    const CnnConv *p=job->p;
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
    const int rgb=p->ci==3?p->spu[0]:0, blocks=ci/tile, keep=p->ci==16;
    // All lengths below are in INT16 words. RGB keeps two pairs per tap.
    // One load per output group holds all nine RGB or 16-channel taps.
    // Wider filters stream in blocks, shared across 32 pixels when paired.
    const int taps=rgb||keep?9:1, span=rgb?16:tile*8, parts=rgb||keep?1:9*blocks;

    const uint32_t input=(uint32_t)src, output=(uint32_t)dst, weights=(uint32_t)p->weight;
    // Each hart has private PCORE registers and its own half of SCRATCH.
    SpatialScratch *s=(SpatialScratch *)(pid*(SRAM_SIZE/2));
    // One packed RGB instruction always produces two sums. Constrain
    // the active cores even for future stems wider than 32 channels.
    // conv3x3 uses the same bound to advance to the next group.
#if NUM_PCORE > 4
    const int group=job->group;
#else
    const int group=NUM_PCORE;
#endif
    for(int c=start;c<co;c+=dc) {
        int nc=(co-c)>>3;
        if(nc>group) nc=group;
        int cores=nc*repeat;
        int n=nc*8, count=cores*128*multi;
        // nc groups compute distinct channels. With 16 outputs on Gen1
        // each group broadcasts its filter to two cores covering different
        // pixels. For wider outputs all four cores share the input instead.
        > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].yconv::w[0:span*taps/8-1][:];
        > $ws := DTYPE(INT16)MEM(weights,co/8,parts,taps,tile*8)[c/8:c/8+nc-1][$][:][0:span-1];
        > $xd := DTYPE(INT16)PCORE(nc,repeat)[*][:].THREAD[0:threads-1].yconv::x[0:tile*multi/8-1][:];
        // Both harts build private := templates before hart 0 uploads the
        // shared program and table. This avoids a pause between early commands.
        if(c==start) { ztaTaskYield(); }
        if(!c && !pid) {
            ztaInitPcore(zta_pcore_img);
            // On entry the 2 KiB output tile is dead. Neither dots nor
            // coefficients alias this staging area. Program once before
            // yielding to the other HART, which shares both lane tables.
            ztaInitFpuStream(p->spu,(uint32_t)s->scaled);
        }
        loadSpatialParams(p,c,n,nc,repeat);
        > EXE_LOCKSTEP(yconv::expand,cores);
        > $wd <= $ws[0];
        ztaTaskYield();
        // Gather scale then bias in core, thread, pixel, lane order.
        > DTYPE(INT16)SCRATCH((uint32_t)s->coeff,4*count)[:] <=
        > DTYPE(INT16) FOR(A=0:1) PCORE(cores)[:].THREAD[:].yconv::x(2,4,8)[A][0:2*multi-1][:];
        // Finish reading x before the first activation can overwrite it.
        > BARRIER;
        // Cache the read descriptor once per group. PCORE exports
        // [group][replica][thread][sum][lane]. For RGB, sum selects
        // the row before walking its columns. For other filters the
        // sums are adjacent pixels. In both cases gather eight bytes
        // from each group before advancing to the next pixel.
        //
        // A 3x10 tile has 15 active threads. The FPU still consumes
        // 16 physical slots per core. Clip the thread loop only.
        // Reducing the pitch to 15 would shift every subsequent core.
        > $packed := DTYPE(INT8) FOR(P=0:repeat-1) FOR(T=0:threads-1) FOR(A=0:multi-1) FOR(J=0:nc-1) FOR(L=0:7)
        > SCRATCH((uint32_t)s->scaled,nc,repeat,16,multi,8)[J][P][T][A][L];
        // Replace the descriptor for the two vertical RGB sums.
        if(rgb) {
            > $packed := DTYPE(INT8) FOR(A=0:1) FOR(P=0:repeat-1) FOR(T=0:15) FOR(J=0:nc-1) FOR(L=0:7)
            > SCRATCH((uint32_t)s->scaled,nc,repeat,16,2,8)[J][P][T][A][L];
        }
        float *bias=s->coeff+count;
        int row=first,col=0,prevRow=-1,prevCol=0;
        for(;;) {
            if(row<end) {
                int y0=row*st-1, x0=col*st-1;
                if(rgb) {
                    loadRGB(input,h,y0,col,cols,nc,repeat,zero);
                    > EXE_LOCKSTEP(yconv::rgb,cores);
                    // Hand the ALU to the other HART once, while this
                    // pair is running. A second yield after FPU issue
                    // cost about 55k clocks on a 224x224 RGB replay.
                    ztaTaskYield();
                } else {
                    > EXE_LOCKSTEP(yconv::clearSpatial,cores);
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
                    > EXE_LOCKSTEP(yconv::finishSpatial,cores);
                }
                // The RGB entry already exported its two sums. Other
                // filters needed a separate finish after their last tap.
                // PACK32 can precede the previous tile's store. The
                // FPU on this VM consumes the preceding sum before its
                // SCRATCH range is available to the pack. Keep the next
                // FPU command below the read of the old scaled vector.
                > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*cores,128,2)[:][:][:] <=
                > PACK32 DTYPE(INT16)PCORE(cores)[:].THREAD[:].yconv::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
            }
            // The SCRATCH read waits for this VM's mapped output.
            // Issue it before the next FPU command reuses scaled.
            // Bound the store by this HART's exclusive end, including
            // a final partial tile in a slice with no following MAC.
            if(prevRow>=0) {
                > DTYPE(INT8)MEM(output,end,out,co)[prevRow:prevRow+rows-1][prevCol:prevCol+cols-1][c:c+n-1] <= $packed;
            }
            if(row>=end) break;
            // The next tile can accumulate while this batch is running.
            if(rgb==4) {
                mapRgbTile(s,count,repeat);
            } else {
                > REMAP(0) FPU.V.MAC(N=count,y=(int8 *)s->scaled,A=(float *)bias,x1=(int32 *)s->dot,x2=(float *)s->coeff);
            }
            if(!rgb) { ztaTaskYield(); }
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
#if NUM_PCORE > 4
    int dc=job->group*8;
#else
    int dc=NUM_PCORE*8;
#endif
    int start=0;
    // Alternate whole output groups when possible. For a single group
    // or an odd group count split on a tile-row boundary instead.
    if(co%(2*dc)==0) {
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
// SW/models/tools/cnn/quant.py packs the weights offline. Keep the fast-path predicates in
// cnn.h consistent with dense_pairs and pointwise_packed. Selecting the wrong
// layout swaps taps silently. Each path fences all writes and signals one job.
void kernel_cnn_conv(uint32_t job, const CnnConv *p, const int8_t *src,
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
    CnnScratch *s=(CnnScratch *)0;
    // A one-pixel map cannot share filters across 16 pixels. Its schema
    // 2 layout partitions the output channels across threads instead.
    if(flat && p->extended && h==1) {
        cnnVector(p,src,dst);
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    if(NUM_THREAD_PER_CORE==16 && ((p->extended && flat) || cnnUsePointwise(ci,k,st,p->depthwise))) {
        cnnPointwise(p,src,dst,first,end);
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    if(cnnPacked3x3(p)) {
        int square=cnnUse4x4(out,ci,co,k,0) && (end-first)%4==0;
        // Pair 4x4 tiles horizontally at width 40 or vertically at width 20.
        // Width 10 uses three 3x10 tiles and one separate row. This limits
        // invalid work at the right edge. The tile size counts pixels, not MACs.
        const int tile=ci%64==0?32:ci%32==0?16:8;
        const int band=end-first;
        // RGB rows with an odd number of 16-pixel groups can still
        // use both pairs of cores. MEM clips the last replica against
        // the true output width. A 112-wide row now takes four tiles
        // instead of seven. Only the last tile has invalid pixels.
        const int repeat=NUM_PCORE>=4 && co==16 &&
            (ci==3 ? out>=32 && out%16==0 : band%2==0 && out%16==0) ? 2 : 1;
        const int pairable=square ? (out%8==0 || band%8==0) : band%2==0;
        // With 16 outputs two pairs of cores split the pixels. Each pair
        // can also run two sums when the band covers four complete rows.
        const int canPair=NUM_PCORE<=4 || co<=32;
        const int narrow=canPair && out==10 && band%3==0 && ci%32==0 && co%32==0;
        const int paired=canPair && (repeat==1 || band%4==0) && (ci==16 || ci%32==0) && pairable;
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
#if NUM_PCORE > 4
        job3.group=multi==2 ? 4:NUM_PCORE;
#endif
        ztaDualHartExecute(conv3x3,&job3);
        > BARRIER;
        ztaJobDone(job);
        return;
    }
    if(NUM_THREAD_PER_CORE==16 && cnnUseDepthwise(k,st,p->depthwise)) {
        if(first<end) {
            // On Gen1 the packed 4x4 path wins for full groups of 64
            // channels at these sizes. Keep the 80-channel tail and
            // 7x7 filter on the larger spatial tiles.
            if(k==3 && co%64==0 && (out==20 || (out==10 && st==2)))
                cnnPackedDepthwise(p,src,dst,first,end);
            else
                cnnDepthwise(p,src,dst,first,end);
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
void kernel_cnn_pack(uint32_t job,const uint8_t *src,int8_t *dst,int pixels,const int16_t *stream) {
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
void kernel_cnn_move(uint32_t job,const CnnRoute *p,int count,int pixels,int pitch,int8_t *dst) {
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
void kernel_cnn_up(uint32_t job,const CnnRoute *p,int rows,int cols,int8_t *dst) {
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
void kernel_cnn_add(uint32_t job,const CnnAdd *p,const int16_t *clip,int count,const int8_t *a,const int8_t *b,int8_t *dst) {
    int block=NUM_THREAD_PER_CORE*VECTOR_WIDTH;
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)clip);
    > DTYPE(INT16)PCORE(NUM_PCORE)[*].yadd::coeff[:] <= DTYPE(INT16)MEM((uint32_t)p,8)[:];
    for(int i=0;i<count;i+=NUM_PCORE*block) {
        int np=(count-i+block-1)/block;
        if(np>NUM_PCORE) np=NUM_PCORE;
        // Clip the last beat to the logical length. Examples include
        // 14*14*40 (32 extra bytes) and 7*7*96 (96 extra bytes).
        // The next arena allocation may be live while this one drains.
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
void kernel_cnn_pool(uint32_t job,int side,const int8_t *src,int8_t *tmp,int8_t *dst,const int16_t *stream) {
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
void kernel_cnn_yolo_max(uint32_t job,const int8_t *src,int8_t *maxima,int bytes) {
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
void kernel_cnn_yolo_qkv(const int8_t *src,int count,int padded,int head,int zero,uint16_t *out) {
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
void kernel_cnn_yolo_result(const uint16_t *src,int rows,float ratio,int zero,const int16_t *clip,int8_t *dst) {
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

#ifdef TEST_KERNEL
// Test-only mixed command sequences. Each VM uses its own SCRATCH half.
static void mapDependency(void *arg,int pid) {
    uint32_t *p=(uint32_t *)arg, src=p[0],dst=p[1]+pid*64,mark=p[2];
    uint32_t addr=pid*(SRAM_SIZE/2);
    > DTYPE(INT16)SCRATCH(addr,32)[:] <= DTYPE(INT16)MEM(src,32)[:];
    > DTYPE(INT8)SCRATCH(addr+128,64)[:] <= DTYPE(INT8)MEM(mark,64)[:];
    > FPU.V.MAC(N=16,y=(float *)addr+64,x1=(int32 *)addr),
    > REMAP(2) FPU.V.MAC(N=16,y=(int8 *)addr+128,x1=(float *)addr+64);
    // Odd count, even pitch. Every row has one guard byte and a
    // different ending position within its final 16-byte beat.
    > REMAP(3) FPU.V.MAC(N=5,R=3,y=(int8 *)addr+158:6,x1=(int32 *)addr);
    > DTYPE(INT8)MEM(dst,64)[:] <= DTYPE(INT8)SCRATCH(addr+128,64)[:];
}

// Sentinel is filled with 0xa5. The host checks every byte after
// completion, including padding. Each pair is one launch with no
// explicit hardware fence between operations. Use the existing table
// builder twice with different callbacks. The second pass must see
// the replacement table on its first result.
// A separate back-to-back batch exercises reload during a prior drain.
void kernel_test_fpu_maps(uint32_t job,const int16_t *first,const int16_t *second,
                          const int32_t *data, const uint8_t *sentinel, uint8_t *result) {
    // 0..2047 table, 2048..2111 input, 4096..8703 annotated outputs.
    int32_t *x=(int32_t *)2048;
    uint8_t *out=(uint8_t *)4096;
    uint32_t src=(uint32_t)data,mark=(uint32_t)sentinel,dst=(uint32_t)result;
    > DTYPE(INT16)SCRATCH((uint32_t)x,32)[:] <= DTYPE(INT16)MEM(src,32)[:];
    for(int pass=0;pass<2;pass++) {
        ztaInitFpuStream(pass?second:first,0);
        for(int n=1;n<=16;++n) {
            > DTYPE(INT8)SCRATCH((uint32_t)out,36,128)[:][:] <= DTYPE(INT8)MEM(mark,36,128)[:][:];
            // The legacy continuation generates the same EXE command as a
            // comma. Vary both opcodes independently without 36 copies.
            for(int pair=0;pair<36;pair++) {
                uint8_t *q=out+pair*128;
                switch(pair/6) {
                case 0:
                    > REMAP(0) FPU.V.MAC(N=n,y=(int8 *)q+4,x1=(int32 *)x)...;
                    break;
                case 1:
                    > REMAP(1) FPU.V.MAC(N=n,y=(int8 *)q+4,x1=(int32 *)x)...;
                    break;
                case 2:
                    > REMAP(2) FPU.V.MAC(N=n,y=(int8 *)q+4,x1=(int32 *)x)...;
                    break;
                case 3:
                    > REMAP(3) FPU.V.MAC(N=n,y=(int8 *)q+4,x1=(int32 *)x)...;
                    break;
                case 4:
                    > FPU.V.MAC(N=n,y=(int16 *)q,x1=(int32 *)x)...;
                    break;
                default:
                    > FPU.V.MAC(N=n,y=(float *)q,x1=(int32 *)x)...;
                }
                q+=64;
                switch(pair%6) {
                case 0:
                    > REMAP(0) FPU.V.MAC(N=n,y=(int8 *)q+2,x1=(int32 *)x);
                    break;
                case 1:
                    > REMAP(1) FPU.V.MAC(N=n,y=(int8 *)q+2,x1=(int32 *)x);
                    break;
                case 2:
                    > REMAP(2) FPU.V.MAC(N=n,y=(int8 *)q+2,x1=(int32 *)x);
                    break;
                case 3:
                    > REMAP(3) FPU.V.MAC(N=n,y=(int8 *)q+2,x1=(int32 *)x);
                    break;
                case 4:
                    > FPU.V.MAC(N=n,y=(int16 *)q,x1=(int32 *)x);
                    break;
                default:
                    > FPU.V.MAC(N=n,y=(float *)q,x1=(int32 *)x);
                }
            }
            // This is the consumer of the whole batch. The trace
            // must report one FPU launch per command pair.
            > DTYPE(INT8)MEM(dst,36,128)[:][:] <= DTYPE(INT8)SCRATCH((uint32_t)out,36,128)[:][:];
            dst+=36*128;
        }
    }
    // The second table is live here. Pre-stage the first table in
    // unused SCRATCH before the first batch. Loading it after the batch
    // would serialize memory operations and hide a missing drain.
    uint32_t next=(uint32_t)(first+1);
    > DTYPE(INT16)SCRATCH(12288,1024)[:] <= DTYPE(INT16)MEM(next,1024)[:];
    > DTYPE(INT8)SCRATCH((uint32_t)out,16,128)[:][:] <= DTYPE(INT8)MEM(mark,16,128)[:][:];
    > BARRIER;
    // Finish with map 0, segment 0 so that the first coefficient write
    // would collide if the program command were allowed to overtake it.
    // 4 FPU commands, one DP launch. Each half of a vector has its own
    // tag. x stays fixed across the repeats and y strides eight bytes.
    > REMAP(3) FPU.V.MAC(N=4,R=63,y=(int8 *)out+516:8,x1=(int32 *)x+4),
    > REMAP(2) FPU.V.MAC(N=4,R=63,y=(int8 *)out+512:8,x1=(int32 *)x+0),
    > REMAP(1) FPU.V.MAC(N=4,R=63,y=(int8 *)out+4:8,x1=(int32 *)x+12),
    > REMAP(0) FPU.V.MAC(N=4,R=63,y=(int8 *)out+0:8,x1=(int32 *)x+8);
    // Intentionally no fence or output read before this command.
    // It must stay behind every older mapped write on this HART.
    > FPU.PROGRAM_SPU(src=12288,maps=4);
    > BARRIER;
    > REMAP(0) FPU.V.MAC(N=4,R=63,y=(int8 *)out+1024:8,x1=(int32 *)x+8),
    > REMAP(1) FPU.V.MAC(N=4,R=63,y=(int8 *)out+1028:8,x1=(int32 *)x+12),
    > REMAP(2) FPU.V.MAC(N=4,R=63,y=(int8 *)out+1536:8,x1=(int32 *)x+0),
    > REMAP(3) FPU.V.MAC(N=4,R=63,y=(int8 *)out+1540:8,x1=(int32 *)x+4);
    > DTYPE(INT8)MEM(dst,16,128)[:][:] <= DTYPE(INT8)SCRATCH((uint32_t)out,16,128)[:][:];
    > BARRIER;
    // Both HARTs issue an FP32 producer and mapped consumer without
    // an intervening launch. The hazard tracker must hold the read.
    uint32_t args[3]={src,dst+2048,mark};
    ztaDualHartExecute(mapDependency,args);
    > BARRIER;
    ztaJobDone(job);
}
#endif
