// SPDX-License-Identifier: Apache-2.0
#include "../../../base/ztalib.h"
#include "yolo.h"
#include "point.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[NUM_PCORE*16*8];
    float coeff[2*NUM_PCORE*16*8];
    int16_t scaled[NUM_PCORE*16*8];
} YoloPointScratch;
_Static_assert(sizeof(YoloPointScratch)<=SRAM_SIZE/2,"1x1 scratch exceeds one hart");
_Static_assert(sizeof(zta_pcore_img)<=16384,"pointwise program must fit PCORE instruction RAM");

typedef struct {
    const YoloConv *p;
    const int8_t *src;
    int8_t *dst;
    int begin,limit,tile,parts,slots,ww;
    int func[4];
} PointJob;

// Gen1 320, all 41 pointwise layers together took 87081 us.
// Store tile i-1 while tile i still owns the INT32 halves in x[0] and x[1].
// x[2] becomes free after the last activation read. Reuse it for writeback.
// Limit the NHWC store to the submitted pixels, including a short last group.
// Keeping this less frequent code out of the hot loop saves space in 16 KiB TCM.
static __attribute__((noinline)) void storePoint(uint32_t output,int limit,int co,int width,
        int prev,int pos,int start,int stop,int repeat,int nc) {
    > DTYPE(INT8)MEM(output,limit,co/width,width)[prev:pos-1][start:stop][:] <=
    > REMAP(0) DTYPE(INT8) FOR(P=0:repeat-1) FOR(T=0:15) FOR(J=0:nc-1) FOR(L=0:7)
    > PCORE(nc,repeat)[J][P].THREAD[T].point::x[2][L];
}

// Gen1 320, all pointwise layers took 87081 us. Times cover complete layers.
// Verilator, 41 layers, batching and overlap reduced 201.898 to 127.077 ms.
// A 1x1 window can cross a row boundary, so flatten pixels until the slice ends.
// Four cores x 16 threads x 8 lanes give 512 outputs. For each output budget
// 4 bytes for the sum, 8 for FP32 scale and bias, and 2 for the scaled value.
// This uses 7168 bytes in each hart's private half of SCRATCH.
// Replicate the coefficients once per group in PACK32 order. One FPU command
// can then scale the entire tile while PCORE accumulates the next one.
static __attribute__((section(".tcm_text"),noinline,optimize("Os")))
void pointLoop(const PointJob *job,int begin,int limit,int firstC,int stepC,int pid) {
    const YoloConv *p=job->p;
    const int8_t *src=job->src;
    int8_t *dst=job->dst;
    const int *func=job->func;
    const int tile=job->tile,parts=job->parts,slots=job->slots,ww=job->ww;
    // Layer 050 has eight 64-channel blocks. Keep the first three resident
    // and load blocks 3..7 into slot 3 in turn. Four or fewer blocks all fit.
    const int kept=slots-(parts>slots);
    const int tail=(slots-1)*tile;
    // The 32-input streaming fallback skips the resident load entirely.
    const int span=kept ? kept*tile : tile;
    // Each INT16 read supplies two NHWC bytes. Tile sizes and DMA
    // strides below are in packed words, except the final INT8 store.
    const int pairs=p->ci/2, co=p->co;
    const uint32_t input=(uint32_t)src, output=(uint32_t)dst, weights=(uint32_t)p->weight;
    YoloPointScratch *s=(YoloPointScratch *)(pid*(SRAM_SIZE/2));
    for(int c=firstC;c<co;c+=stepC) {
        int nc=(co-c)/8;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        // Use both pairs of cores on a 16-channel tail. Replicate weights
        // across pairs and give each pair a different set of 16 pixels.
        const int repeat=NUM_PCORE==4 && nc==2 ? 2:1;
        const int cores=nc*repeat, pixels=16*repeat;
        int n=nc*8, count=cores*128, width=(co|n)&-(co|n);
        int start=c/width,stop=(c+n)/width-1;
        // Build descriptors with := once. Each <= below issues a transfer.
        > $scd := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[0:1][:];
        > $scs := DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
        > $bid := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[2:3][:];
        > $bis := DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
        > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[0:span-1][:];
        > $wp := DTYPE(INT16)MEM(weights,co/8,pairs/ww,ww*8)[c/8:c/8+nc-1][0:span/ww-1][:];
        > $xd := DTYPE(INT16)PCORE(nc,repeat)[*][:].THREAD[:].point::x[0:tile/8-1][:];
        // Yield switches the issuing task and hardware context. Both harts
        // prepare private descriptors while only hart 0 uploads shared code.
        if(c==firstC) { ztaTaskYield(); }
        if(!c && !pid) {
            ztaInitPcore(zta_pcore_img);
            ztaInitStream((uint32_t)p->spu);
        }
        // Reuse the coefficient registers for the two FP32 vectors before
        // loading the first filter block. The private copies survive that load.
        > $scd <= $scs;
        > $bid <= $bis;
        > EXE_LOCKSTEP(point::expand,cores);
        if(kept) {
            > $wd <= $wp;
        }
        // Retarget the same pair of templates for any streamed blocks.
        if(parts>kept) {
            > $wd := DTYPE(INT16)PCORE(nc,repeat)[:][*].point::w[tail:tail+tile-1][:];
            > $wp := DTYPE(INT16)MEM(weights,co/8,parts,tile*8)[c/8:c/8+nc-1][$][:];
        }
        ztaTaskYield();
        > DTYPE(INT16)SCRATCH((uint32_t)s->coeff,4*count)[:] <=
        > DTYPE(INT16) FOR(A=0:1) PCORE(cores)[:].THREAD[:].point::x(2,2,8)[A][:][:];
        // Complete the read of x before the first activation overwrites it.
        > BARRIER;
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
                    > $xd <= DTYPE(INT16)MEM(input,limit,parts,tile/ww,ww)[pos:pos+pixels-1][ic][:][:];
                    int mac=func[index];
                    > EXE_LOCKSTEP(mac,cores);
                    // The other hart can fetch its inputs during this MAC.
                    ztaTaskYield();
                }
            }
            if(pos!=begin) {
                // Reading SCRATCH waits for the FPU on this hart. Fence the
                // PCORE reload before the SPU reads x for the NHWC store.
                int prev=pos-pixels;
                > DTYPE(INT16)PCORE(cores)[:].THREAD[:].point::x[2][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
                > BARRIER;
                storePoint(output,limit,co,width,prev,pos,start,stop,repeat,nc);
            }
            if(pos>=limit) break;
            > DTYPE(INT16)SCRATCH((uint32_t)s->dot,cores,128,2)[:][:][:] <=
            > PACK32 DTYPE(INT16)PCORE(cores)[:].THREAD[:].point::x(2,VECTOR_WIDTH)[:][:];
            > FPU.V.MAC(N=count,y=(int16 *)s->scaled,A=(float *)bias,x1=(int32 *)s->dot,x2=(float *)s->coeff);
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
        const int block=(NUM_PCORE==4 && co%32==16) ? 32 : 16;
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
void yoloPointwise(const YoloConv *p,const int8_t *src,int8_t *dst,int first,int end) {
    const int pairs=p->ci/2;
    // Up to 96 inputs fit in a thread. Larger reductions use 64 inputs
    // per block, or 32 if the channel count is not divisible by 64.
    const int tile=pairs<=48 ? pairs : (pairs%32==0 ? 32 : 16);
    const int parts=pairs/tile;
    const int slots=tile==32 ? (parts<4 ? parts : 4) : 1;
    // ww counts INT16 words. The low set bit picks an aligned span.
    // For 96 channels a 32-byte span still takes two 128-bit AXI beats.
    const int ww=tile&-tile;
    PointJob job={p,src,dst,first*p->size,end*p->size,tile,parts,slots,ww,{0}};
    int *func=job.func;
    func[0]=tile==48 ? $point::dense96 : tile==40 ? $point::dense80 :
        tile==32 ? $point::dense64 : tile==24 ? $point::dense48 :
        parts==1 ? $point::dense32 : $point::stream32;
    func[1] = $point::block1;
    func[2] = $point::block2;
    func[3] = $point::block3;
    ztaDualHartExecute(pointHart,&job);
}
