// SPDX-License-Identifier: Apache-2.0
// Channel operations and planar RGB packing. See channel.p for the
// matching vector arithmetic. Each operation chooses its parallel axis
// from the shape. A one-pixel projection shares the input across threads
// and streams private filters. A narrow spatial mean shares the channels
// and splits pixels. A gate reuses one vector of factors across pixels.
//
// For a mean, combine all contributions before scaling or rounding.
// For a gate, subtract both zero points before multiplying. These paths
// keep the ordinary FPU INT16 result for chan::round and clip on the
// PCORE store. The vector projection uses its own output curve. Changing
// these to a mapped byte MAC would change where narrowing occurs.
//
// RGB input uses three PCORE maps on the incoming R, G and B planes.
// SCATTER assigns pixels to threads, rgb::zip transposes locally, and a
// CONCURRENT read drains contiguous NHWC bytes. The four activation maps
// of the first convolution operate later, in the two FPU lanes. Keep the
// load and store traversals paired even when changing the transfer span.

#include "../../../base/ztalib.h"
#include "cnn.h"
#include "move.h"
#include "channel.p.img"

>DECLARE_MODULE;

// One result per lane in all three paths. The 4-core configuration
// uses 512*(4+4+4+2)=7168 bytes. Both HARTs may run without sharing
// SCRATCH. The other HART can issue DDR traffic during an FPU vector.
#define WIDTH (NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH)
typedef struct {
    int32_t dot[WIDTH];
    float scale[WIDTH],bias[WIDTH];
    int16_t scaled[WIDTH];
} ChannelScratch;
_Static_assert(sizeof(ChannelScratch)<=SRAM_SIZE/2,"channel scratch exceeds one hart");
_Static_assert(sizeof(zta_pcore_img)<=16384,"channel program too large");

typedef struct {
    const CnnConv *p;
    const int8_t *src;
    int8_t *dst;
} VectorJob;

static void vectorHart(void *arg,int pid) {
    const VectorJob *job=(const VectorJob *)arg;
    const CnnConv *p=job->p;
    int ci=p->ci,co=p->co,blocks=(ci+15)/16;
    uint32_t input=(uint32_t)job->src, output=(uint32_t)job->dst;
    uint32_t weights=(uint32_t)p->weight;
    ChannelScratch *s=(ChannelScratch *)(pid*(SRAM_SIZE/2));
    // Each HART owns disjoint output tiles. For short vectors
    // the second has no work and returns early.
    for(int c=pid*WIDTH;c<co;c+=2*WIDTH) {
        int n=co-c<WIDTH?co-c:WIDTH;
        // Match the active core count across overlapping HARTs. With
        // 4 vs 1 cores, a 520-output Verilator case lost most of the
        // first strip on cores 1..3. Pad only the last weight transfer.
        // Scale, bias, FPU length and the store still use the live n.
        int np=co>WIDTH?NUM_PCORE:(n+127)/128;
        int count=np*128;
        // Each group of 8 outputs occupies 128 contiguous bytes per
        // input strip. The last strip pads weights offline. A 1000-wide
        // head has only 488 live outputs in the second tile.
        > $wd := DTYPE(INT16)PCORE(np)[:].THREAD[:].gemv::w[:][:];
        > $ws := DTYPE(INT16)MEM(weights,blocks,co/8,64)[$][c/8:c/8+count/8-1][:];
        > DTYPE(INT16)SCRATCH((uint32_t)s->scale,2*n)[:] <= DTYPE(INT16)MEM((uint32_t)p->scale,co/8,16)[c/8:(c+n)/8-1][:];
        > DTYPE(INT16)SCRATCH((uint32_t)s->bias,2*n)[:] <= DTYPE(INT16)MEM((uint32_t)p->bias,co/8,16)[c/8:(c+n)/8-1][:];
        > EXE_LOCKSTEP(gemv::clear,np);
        for(int i=0;i<blocks;i++) {
            > DTYPE(INT16)PCORE(np)[*].gemv::input[:] <= PAD(0) DTYPE(INT16)MEM(input,ci/2)[8*i:8*i+7];
            > $wd <= $ws[i];
            > EXE_LOCKSTEP(gemv::dot,np);
            ztaTaskYield();
        }
        > EXE_LOCKSTEP(gemv::finish,np);
        > DTYPE(INT16)SCRATCH((uint32_t)s->dot,count,2)[:][:] <= PACK32 DTYPE(INT16)PCORE(np)[:].THREAD[:].gemv::w(2,VECTOR_WIDTH)[:][:];
        > FPU.V.MAC(N=n,y=(int16 *)s->scaled,A=(float *)s->bias,x1=(int32 *)s->dot,x2=(float *)s->scale);
        ztaTaskYield();
        > DTYPE(INT16)PCORE(np)[:].THREAD[:].gemv::w[0][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
        > BARRIER;
        > DTYPE(INT8)MEM(output,co)[c:c+count-1] <= REMAP(0) DTYPE(INT8)PCORE(np)[:].THREAD[:].gemv::w[0][:];
    }
}

// Gen1 at 224, 20 vectors took 320609 RTL cycles and 3458 us on board.
// The last 1024 -> 1000 reads 1024000 bytes once. RTL took 74011 cycles
// (13.84 useful filter bytes/clock). The live board took 889 us (9.22).
// Repacking here would touch more bytes than this projection. The rates
// include setup. The caller owns the barrier and single job completion.
void cnnVector(const CnnConv *p,const int8_t *src,int8_t *dst) {
    VectorJob job={p,src,dst};
    // Upload the program once before either HART starts work.
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)p->spu);
    ztaDualHartExecute(vectorHart,&job);
}

typedef struct {
    const CnnChannel *p;
    uint32_t src, gate, dst;
} ChannelJob;

static void channelHart(void *arg,int pid) {
    const ChannelJob *job=(const ChannelJob *)arg;
    const CnnChannel *p=job->p;
    int pixels=p->pixels,co=p->channels,zx=p->zero,zg=p->otherZero,zy=p->outZero;
    uint32_t src=job->src, gate=job->gate, dst=job->dst;
    ChannelScratch *s=(ChannelScratch *)(pid*(SRAM_SIZE/2));
    float twice=p->twice;
    // Broadcast assigns eight channels per core and 16 pixels per tile.
    // Reduction assigns eight channels per thread and 8 pixels per load.
    // Holding the sum until the end avoids an intermediate DDR tensor.
    int group=gate?NUM_PCORE*8:WIDTH;
    // With one narrow broadcast group, replicate the factors across
    // otherwise idle cores. Each replica handles a different set of
    // 16 pixels. Interleave consecutive full tiles across HARTs and
    // clip the final transfer against the real number of pixels.
    // Replica order on the store must match the input and PACK32.
    // Gen1 RTL, 56x56x16. Interleaving tiles dropped this gate from
    // 158021 to 126828 cycles. Replicating the two channel groups
    // and moving the final clip to SPU brought it to 64596 cycles.
    // The board measured 1031 us before those last two changes.
    const int repeat=gate && co<group && group%co==0 ? group/co:1;
    const int tile=16*repeat;
    const int split=gate && co<=group && pixels>tile;
    for(int c=split?0:pid*group;c<co;c+=2*group) {
        int n=co-c<group?co-c:group;
        // Keep the same core mask across strips (see vectorHart).
        int nc=n/8;
        int np=gate?nc*repeat:co>WIDTH?NUM_PCORE:(n+127)/128;
        int count=np*128;
        int width=(co|n)&-(co|n);
        int start=c/width, end=(c+n)/width-1;
        > DTYPE(INT16)PCORE(np)[*].chan::zx <= INT16(zx);
        > DTYPE(INT16)PCORE(np)[*].chan::zy <= INT16(zy);
        if(gate) {
            > DTYPE(INT16)PCORE(np)[*].chan::zg <= INT16(zg);
            > DTYPE(INT8)PCORE(nc,repeat)[:][*].chan::factor[:] <= DTYPE(INT8)MEM(gate,co)[c:c+n-1];
        } else {
            > EXE_LOCKSTEP(chan::clear,np);
            for(int i=0;i<pixels;i+=8) {
                > DTYPE(INT8) FOR(K=0:7) FOR(J=0:np-1) FOR(T=0:15) FOR(L=0:7)
                > PCORE(np)[J].THREAD[T].chan::x[K][L] <=
                > PAD(zx) DTYPE(INT8)MEM(src,pixels,co/8,8)[i:i+7][c/8:c/8+count/8-1][:];
                > EXE_LOCKSTEP(chan::sum8,np);
                ztaTaskYield();
            }
            > EXE_LOCKSTEP(chan::finish,np);
        }
        int limit=gate?pixels:1;
        for(int i=split?pid*tile:0;i<limit;i+=split?2*tile:tile) {
            if(gate) {
                > DTYPE(INT8) FOR(R=0:repeat-1) FOR(T=0:15) FOR(J=0:nc-1) FOR(L=0:7) PCORE(nc,repeat)[J][R].THREAD[T].chan::x[0][L] <=
                > DTYPE(INT8)MEM(src,pixels,co/width,width)[i:i+tile-1][start:end][:];
                > EXE_LOCKSTEP(chan::gate,np);
            }
            > DTYPE(INT16)SCRATCH((uint32_t)s->dot,count,2)[:][:] <= PACK32 DTYPE(INT16)PCORE(np)[:].THREAD[:].chan::x(2,VECTOR_WIDTH)[:][:];
            > FPU.V.MAC(N=count,y=(int16 *)s->scaled,x1=(int32 *)s->dot,c=(float)twice);
            ztaTaskYield();
            > DTYPE(INT16)PCORE(np)[:].THREAD[:].chan::x[0][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
            > EXE_LOCKSTEP(chan::round,np);
            if(gate) {
                > DTYPE(INT8)MEM(dst,pixels,co/width,width)[i:i+tile-1][start:end][:] <=
                > REMAP(0) DTYPE(INT8) FOR(R=0:repeat-1) FOR(T=0:15) FOR(J=0:nc-1) FOR(L=0:7) PCORE(nc,repeat)[J][R].THREAD[T].chan::x[0][L];
            } else {
                > DTYPE(INT8)MEM(dst,co)[c:c+count-1] <= REMAP(0) DTYPE(INT8)PCORE(np)[:].THREAD[:].chan::x[0][:];
            }
        }
        // A full eight-core gate exports 16 x 64 bytes. Its final
        // store can still be reading x[0] when this same HART starts
        // the next channel group in those registers. On a 196 x 144
        // gate, pixels 194 and 195 received the raw input of pixels
        // 2 and 3, channels 128..143, in their first 16 output bytes.
        // Drain before the next group starts, outside the pixel loop.
        // The 512-result four-core path has no such outstanding read
        // in the measured schedule. Keep its shorter dispatch intact.
        if(NUM_PCORE>4 && gate && c+2*group<co) {
            > BARRIER;
        }
    }
}

// One core per group of eight channels. All 16 threads read
// consecutive pixels, with eight such strips in each submission.
// Transfer only the partial vectors through the local SRAM. Each
// core then replicates its merged sum on all threads. Thread zero
// alone is exported. Rounding, scaling and clipping happen once.
// The wider path above remains useful when channels fill the cores.
static void narrowMean(const ChannelJob *job) {
    const CnnChannel *p=job->p;
    int pixels=p->pixels,co=p->channels,np=co/8,zx=p->zero,zy=p->outZero;
    uint32_t src=job->src,dst=job->dst;
    ChannelScratch *s=(ChannelScratch *)0;
    float twice=p->twice;
    > DTYPE(INT16)PCORE(np)[*].chan::pixels <= INT16(pixels);
    > DTYPE(INT16)PCORE(np)[*].chan::zx <= INT16(zx);
    > DTYPE(INT16)PCORE(np)[*].chan::zy <= INT16(zy);
    > EXE_LOCKSTEP(chan::clear,np);
    for(int i=0;i<pixels;i+=128) {
        > DTYPE(INT8) FOR(K=0:7) FOR(T=0:15) FOR(J=0:np-1) FOR(L=0:7)
        > PCORE(np)[J].THREAD[T].chan::x[K][L] <=
        > PAD(0) DTYPE(INT8)MEM(src,pixels,np,8)[i:i+127][:][:];
        > EXE_LOCKSTEP(chan::stripe,np);
    }
    // This is a PCORE -> SCRATCH -> PCORE round trip, not an FPU
    // dependency. Fence both sides before join reads the partials
    // and reuses address zero for PACK32. Omitting both fences
    // passed the image replay but gave -16 instead of -20 on the
    // 129x8 negative test. The 4096x8 case tests -32768 directly.
    > DTYPE(INT16)SCRATCH(0,np*128)[:] <= DTYPE(INT16)PCORE(np)[:].THREAD[:].chan::x[0][:];
    > BARRIER;
    > DTYPE(INT16)PCORE(np)[:].chan::partial[:][:] <= DTYPE(INT16)SCRATCH(0,np*128)[:];
    > BARRIER;
    > EXE_LOCKSTEP(chan::join,np);
    > DTYPE(INT16)SCRATCH((uint32_t)s->dot,co,2)[:][:] <= PACK32 DTYPE(INT16)PCORE(np)[:].THREAD[0].chan::x(2,VECTOR_WIDTH)[:][:];
    > FPU.V.MAC(N=co,y=(int16 *)s->scaled,x1=(int32 *)s->dot,c=(float)twice);
    > DTYPE(INT16)PCORE(np)[:].THREAD[0].chan::x[0][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,co)[:];
    > EXE_LOCKSTEP(chan::round,np);
    > DTYPE(INT8)MEM(dst,co)[:] <= REMAP(0) DTYPE(INT8)PCORE(np)[:].THREAD[0].chan::x[0][:];
}

void kernel_cnn_channel(uint32_t job,const CnnChannel *p,const int8_t *src,const int8_t *gate,
                        int8_t *dst,const int16_t *clip) {
    ChannelJob task={p,(uint32_t)src,(uint32_t)gate,(uint32_t)dst};
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)clip);
    if(!gate && p->channels<=NUM_PCORE*8 && p->pixels>=128 && p->pixels<=4096)
        narrowMean(&task);
    else
        ztaDualHartExecute(channelHart,&task);
    > BARRIER;
    ztaJobDone(job);
}

// Fuse normalization and the planar-to-NHWC transpose. The SPU sees
// unsigned RGB on load. The outgoing low byte is already signed INT8.
// Split planes explicitly so no user of the generic copy kernel changes.
void kernel_cnn_rgb(uint32_t job,const uint8_t *src,int8_t *dst,int pixels,const int16_t *maps) {
    uint32_t input=(uint32_t)src,output=(uint32_t)dst;
    // The resize node can hand us an ordinary 8-byte-aligned
    // shared buffer. Select the widest safe burst independently of
    // the page-aligned model arena used on the output side.
    int align=input|pixels|WIDTH, span=align&-align;
    ztaInitPcore(zta_pcore_img);
    ztaInitStream((uint32_t)maps);
    // Bank order matters. SCATTER distributes eight consecutive
    // pixels over eight threads. A second group fills threads 8..15.
    // Logical pixel = (((lane*2+bank)*NUM_PCORE+core)*8+thread).
    // Use the same outer order in the CONCURRENT write, with each
    // eight-pixel group now occupying 24 consecutive output bytes.
    //
    // A CONCURRENT load inserts a MEM -> SCRATCH pass. In that
    // schedule the three REMAPs missed the PCORE input port and a
    // ramp starting at zero produced 0 instead of -128. Keep the
    // direct SCATTER load and the distinct maps. In the 224 replay
    // this cut packing from 185128 to 65525 cycles.
    > EXE_LOCKSTEP(rgb::init,NUM_PCORE);
    for(int i=0;i<pixels;i+=WIDTH) {
        for(int map=0;map<3;map++) {
            > REMAP(map) SCATTER DTYPE(UINT8) FOR(L=0:7) FOR(B=0:1) FOR(J=0:NUM_PCORE-1) FOR(T=0:7)
            > PCORE(NUM_PCORE)[J].THREAD(2,8)[B][T].rgb::planes[map][L] <=
            > DTYPE(UINT8)MEM(input,3,pixels/span,span)[map][i/span:(i+WIDTH)/span-1][:];
        }
        > EXE_LOCKSTEP(rgb::zip,NUM_PCORE);
        // A 3-byte store at byte 4095 crosses a 4 KiB AXI boundary.
        // Flatten only the NHWC output in aligned 128-byte spans.
        > DTYPE(INT8)MEM(output,3*pixels/128,128)[3*i/128:3*(i+WIDTH)/128-1][:] <=
        > DTYPE(INT8) CONCURRENT FOR(L=0:7) FOR(B=0:1) FOR(J=0:NUM_PCORE-1)
        > PCORE(NUM_PCORE)[J].rgb::interleaved(2,3,8,8)[B][:][:][L];
    }
    > BARRIER;
    ztaJobDone(job);
}
