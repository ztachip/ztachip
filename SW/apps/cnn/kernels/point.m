// SPDX-License-Identifier: Apache-2.0
// Pointwise convolution on an NHWC image. A 1x1 filter has no spatial
// halo, so flatten only the requested rows into [begin,limit) pixels.
// The reduction runs over input channels. Each lane produces a different
// output channel. For a single spatial position see channel.m instead.
//
// Use pointHart to choose ownership. Alternate complete 32-channel groups
// on four cores when they divide evenly between issuers. Otherwise split
// pixels. Broadcast short groups to replicas to keep more pixels in flight.
// The number of live channels controls the DDR bounds. The execution mask
// must stay compatible with the other HART even when a tail is shorter.
//
// pointLoop prepares descriptors once per group. Expand coefficients in
// the same core, replica, thread, pixel and lane order as PACK32. HART 0
// programs the FPU maps before the first use. Accumulate every strip of
// one pixel before scaling it once. Read the previous mapped byte tile
// before the next MAC overwrites it and drain the final tile on exit.
// A task yield changes who issues commands. Only a dependency or barrier
// guarantees completion. See point.p for the private register aliases.

#include "../../../base/ztalib.h"
#include "cnn.h"
#include "point.p.img"

>DECLARE_MODULE;

// At most eight core/pixel pairs per HART. Four cores can compute
// two pixels per thread. Eight cores use only one. With 16 threads,
// eight lanes and 14 bytes per result this reserves 14,336 of 16,384
// bytes. Keep both HARTs private. There is no implicit CONCURRENT tile.
typedef struct {
    int32_t dot[8*16*8];
    float coeff[2*8*16*8];
    int16_t scaled[8*16*8];
} CnnPointScratch;
_Static_assert(sizeof(CnnPointScratch)<=SRAM_SIZE/2,"1x1 scratch exceeds one hart");
_Static_assert(sizeof(zta_pcore_img)<=16384,"pointwise program must fit PCORE instruction RAM");

typedef struct {
    const CnnConv *p;
    const int8_t *src;
    int8_t *dst;
    int begin,limit,tile,parts,slots,ww,multi;
    int func[4];
} PointJob;

// Only two copies per channel group. Keep their descriptors outside
// the TCM loop to leave room for the reusable mapped-store template.
// Both transfers broadcast to all replicas of the same filter group.
static __attribute__((noinline)) void loadPointParams(const CnnConv *p,int c,int n,int nc,int repeat) {
    int co=p->co;
    > DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[0:1][:] <=
    > DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
    > DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[2:3][:] <=
    > DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
}

// Each core has a single eight-lane scale vector and a bias vector.
// All threads of that core see identical FP32 bits. Copy the 16-thread
// strip once per pixel slot, before the first activation overwrites x.
// A strip is 16 threads x 8 lanes x 2 halfwords. Duplicating inside
// each core gives exactly the PACK32 order. Duplicating the whole
// four-core array would give some lanes another channel's coefficients.
// This also saves two private vectors compared with expanding both
// parameters twice in .p. The 128 shared weight vectors must still fit.
static __attribute__((noinline)) void expandPoint(CnnPointScratch *s,int cores,int multi) {
    for(int i=0;i<multi;i++) {
        > DTYPE(INT16)SCRATCH((uint32_t)s->coeff,2,cores,multi,256)[:][:][i][:] <=
        > DTYPE(INT16) FOR(A=0:1) PCORE(cores)[:].THREAD[:].point::x(2,2,8)[A][:][:];
    }
    > BARRIER;
}

// Gen1 320, all pointwise layers took 87081 us. Times cover complete layers.
// Verilator, 41 layers, batching and overlap reduced 201.898 to 127.077 ms.
// A 1x1 window can cross a row boundary, so flatten pixels until the slice ends.
// On four cores one command processes 512 results, or 1024 with a pair.
// The same scale and bias arrays stay in SCRATCH until the group changes.
static __attribute__((section(".tcm_text"),noinline,optimize("Os")))
void pointLoop(const PointJob *job,int begin,int limit,int firstC,int stepC,int pid) {
    const CnnConv *p=job->p;
    const int8_t *src=job->src;
    int8_t *dst=job->dst;
    const int *func=job->func;
    const int multi=job->multi,tile=job->tile,parts=job->parts,slots=job->slots,ww=job->ww;
    // Layer 050 has eight 64-channel blocks. Keep the first three resident
    // and load blocks 3..7 into slot 3 in turn. Four or fewer blocks all fit.
    const int kept=slots-(parts>slots);
    const int tail=(slots-1)*tile;
    // The 32-input streaming fallback skips the resident load entirely.
    const int span=kept ? kept*tile : tile;
    // Each INT16 read supplies two NHWC bytes. Tile sizes and DMA
    // strides below are in packed words, except the final INT8 store.
    const int pairs=((p->ci+15)&~15)/2, co=p->co;
    const uint32_t input=(uint32_t)src, output=(uint32_t)dst, weights=(uint32_t)p->weight;
    CnnPointScratch *s=(CnnPointScratch *)(pid*(SRAM_SIZE/2));
    for(int c=firstC;c<co;c+=stepC) {
        int nc=(co-c)/8;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        // Both HARTs must retain the same active core count across
        // interleaved MACs. For 28x28x24 -> 88, HART 1 reaches the
        // three-core tail one tile before HART 0. With 4 vs 3 cores
        // the latter lost lanes 57..63 of pixels 384..399. Keep four
        // physical cores and let MEM clip a 24-channel tail. With a
        // single group both HARTs agree, so skip that padding.
        // On eight cores the same rule applies to 3, 5, 6 or 7
        // groups. A divisor of NUM_PCORE can always be replicated.
        if(co>NUM_PCORE*8 && (NUM_PCORE==4 ? nc==3 : (nc&(nc-1)))) nc=NUM_PCORE;
        // An 8- or 16-output tail divides four cores exactly. Broadcast
        // the same filters to 4 or 2 replicas. Each replica computes
        // 16 different pixels, so we still issue four physical cores.
        // Gen1 at 224, 56x56x16 -> 72. RTL took 424397 cycles padding
        // to 32 and 321917 with four replicas for the last 8. The
        // live board measured 2588 us. At 14x14x240 -> 40 (op 027)
        // this saved 38365 RTL cycles. The board measured 695 us.
        // The pixel split need not be a multiple of 64. Each HART
        // clips its own final load and store to its exclusive limit.
        const int repeat=NUM_PCORE==4 ? (nc<=2 ? 4/nc:1) : ((nc&(nc-1)) ? 1:NUM_PCORE/nc);
        const int cores=nc*repeat, pixels=16*repeat*multi;
        int n=nc*8, count=cores*128*multi, width=(co|n)&-(co|n);
        int start=c/width,stop=(c+n)/width-1;
        // Build descriptors with := once. Each <= below issues a transfer.
        > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[0:span-1][:];
        > $wp := DTYPE(INT16)MEM(weights,co/8,pairs/ww,ww*8)[c/8:c/8+nc-1][0:span/ww-1][:];
        > $xd := DTYPE(INT16)PCORE(nc,repeat)[*][:].THREAD[:].point::x[0:tile*multi/8-1][:];
        // Yield switches the issuing task and hardware context. Both harts
        // prepare private descriptors while only hart 0 uploads shared code.
        if(c==firstC) { ztaTaskYield(); }
        if(!c && !pid) {
            ztaInitPcore(zta_pcore_img);
            // The result area is unused until expandPoint has filled both
            // coefficient planes. Stage the bundle here once per call.
            ztaInitFpuStream(p->spu,(uint32_t)s->scaled);
        }
        // Reuse the coefficient registers for the two FP32 vectors before
        // loading the first filter block. The private copies survive that load.
        loadPointParams(p,c,n,nc,repeat);
        > EXE_LOCKSTEP(point::expand,cores);
        if(kept) {
            > $wd <= $wp;
        }
        // Retarget the same pair of templates for any streamed blocks.
        if(parts>kept) {
            > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[tail:tail+tile-1][:];
            // A 48-input strip is 384 bytes. Its second burst can
            // cross a 4 KiB AXI page even with aligned weights. Split
            // by the same power-of-two word span as the resident load.
            > $wp := DTYPE(INT16)MEM(weights,co/8,parts,tile/ww,ww*8)[c/8:c/8+nc-1][$][:][:];
        }
        ztaTaskYield();
        expandPoint(s,cores,multi);
        // The mapped tile is in [group][replica][thread][pixel][lane]
        // order. The read walks the channel groups inside each pixel.
        // Cache the five loop bounds to keep short MACs supplied. The
        // 224 camera replay fell from 1995260 to 1938036 pointwise clocks.
        > $packed := DTYPE(INT8) FOR(P=0:repeat-1) FOR(T=0:15) FOR(A=0:multi-1) FOR(J=0:nc-1) FOR(L=0:7)
        > SCRATCH((uint32_t)s->scaled,nc,repeat,16,multi,8)[J][P][T][A][L];
        float *bias=s->coeff+count;

        // Prime with a MAC and no store. A first resident block clears the
        // sum. Clear explicitly once if all blocks stream through one slot.
        // After the last MAC, run the store once more with pos >= limit.
        // A one-tile submission loses its entire output if this drain is skipped.
        for(int pos=begin;;pos+=pixels) {
            if(pos<limit) {
                if(!kept) {
                    > EXE_LOCKSTEP(point::clear,cores);
                }
                for(int ic=0;ic<parts;ic++) {
                    int index=ic;
                    if(ic>=kept) {
                        index=kept;
                        > $wd <= $wp[ic];
                    }
                    // Only the filters have a rounded pitch. Isolate
                    // the final four packed words within each pixel.
                    // Changing the DDR pitch reads the next pixel instead.
                    int startX=ic*(tile/ww);
                    > $xd <= PAD(0) DTYPE(INT16)MEM(input,limit,p->ci/(2*ww),ww)[pos:pos+pixels-1][startX:startX+tile/ww-1][:];
                    int mac=func[index];
                    > EXE_LOCKSTEP(mac,cores);
                    // The other hart can fetch its inputs during this MAC.
                    ztaTaskYield();
                }
            }
            if(pos!=begin) {
                // Reading scaled waits for our previous FPU operation.
                // Queue the read before recycling this private result tile.
                int prev=pos-pixels;
                > DTYPE(INT8)MEM(output,limit,co/width,width)[prev:pos-1][start:stop][:] <= $packed;
            }
            if(pos>=limit) break;
            // Scale the destination count too. Leaving it at cores*128
            // loses the upper half of the physical cores only for pairs.
            > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*cores,128,2)[:][:][:] <=
            > PACK32 DTYPE(INT16)PCORE(cores)[:].THREAD[:].point::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
            > REMAP(0) FPU.V.MAC(N=count,y=(int8 *)s->scaled,A=(float *)bias,x1=(int32 *)s->dot,x2=(float *)s->coeff);
        }
    }
}

// Gen1 320 board total for Conv1x1, 41 layers, 87081 us.
// Verilator measured 105.969 to 85.726 ms for these 41 layers after splitting work.
// Keep a single owner for every output pixel/channel pair.
static void pointHart(void *data,int pid) {
    const PointJob *job=(const PointJob *)data;
    int begin=job->begin,limit=job->limit;
    int firstC=0, stepC=NUM_PCORE*8;
    const int co=job->p->co;
    // Alternate full groups of output channels to avoid reloading filters.
    // For an odd group or a tail, split the pixels on a tile boundary.
    if(co%(2*stepC)==0) {
        firstC=pid*stepC;
        stepC*=2;
    } else {
        // Split on a full tile for each two-way replica. The MEM
        // bound clips either side for still narrower output groups.
        const int block=co%(NUM_PCORE*8)==NUM_PCORE*4 ? 32 : 16;
        const int mid=begin+((limit-begin+2*block-1)/(2*block))*block;
        if(pid) begin=mid;
        else if(mid<limit) limit=mid;
        if(begin>=limit) return;
    }
    pointLoop(job,begin,limit,firstC,stepC,pid);
}

// Gen1 320, all pointwise layers took 87081 us. Layer 009 took 2720 us.
// Choose an exact reduction once. For layer 009, dense48 uses 24 packed
// words per output lane. Padding to 64 channels would waste 16 MACs per
// output. The extra entry costs program space, checked by the assert above.
void cnnPointwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end) {
    const int pairs=((p->ci+15)&~15)/2;
    // Up to 96 inputs fit in a thread. Larger reductions use 64 inputs
    // per block, or 32 if the channel count is not divisible by 64.
    // 144 and 240 inputs divide into exact blocks of 48. A shorter
    // 16-input remainder path covers every other multiple of eight.
    const int tile=pairs<=48 ? pairs : pairs%32==0 ? 32 :
                   pairs%16==0 ? 16 : pairs%24==0 ? 24 : 8;
    const int parts=pairs/tile;
    const int slots=tile==32 ? (parts<4 ? parts : 4) : 1;
    // ww counts INT16 words. The low set bit picks an aligned span.
    // For 96 channels a 32-byte span still takes two 128-bit AXI beats.
    // A four-word transfer is the largest shared granularity for
    // widths like 24 or 88. Keep the logical DDR pitch in pointLoop.
    const int ww=(p->ci&8) ? 4 : tile&-tile;
    // Exactly 16 real channels occupy one packed vector. A neighboring
    // pixel is another full vector, with no inter-pixel pad. Do not use
    // tile==8 as the predicate. That also admits padded or streamed taps.
    // MEM clips the partner at the HART's exclusive limit. The filter
    // bank and SPU map remain shared by both pixels.
    const int multi=(NUM_PCORE==4 && p->ci==16)?2:1;
    PointJob job={p,src,dst,first*p->size,end*p->size,tile,parts,slots,ww,multi,{0}};
    int *func=job.func;
    func[0]=multi==2 ? $point::pair16 : tile==8 ? (parts==1 ? $point::dense16 : $point::stream16) :
        tile==24 && parts>1 ? $point::stream48 : tile==48 ? $point::dense96 : tile==40 ? $point::dense80 :
        tile==32 ? $point::dense64 : tile==24 ? $point::dense48 :
        parts==1 ? $point::dense32 : $point::stream32;
    func[1] = $point::block1;
    func[2] = $point::block2;
    func[3] = $point::block3;
    ztaDualHartExecute(pointHart,&job);
}
