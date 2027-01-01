// SPDX-License-Identifier: Apache-2.0
// Depthwise schedule for one filter per input channel. Each core carries
// eight channels. Each active thread owns one or two output pixels. See
// cnn_dw.p for the window offsets. Adjacent windows reuse a shared halo.
// For a tile of width w, load (w-1)*stride+k input columns, padding with
// the input zero point. Use the identical rule vertically.
//
// On four cores, assign alternate channel groups to the two HARTs, or
// split whole row bands for a single group. Replicas read different rows.
// Count only live data cores for coefficients and PACK32. The execution
// mask may include another core to match the other issuer. A compact
// 7-wide or 14-wide tile uses 14 threads. A stale 16 in any transfer
// shifts the next core even if the final DDR write is clipped.
//
// Each HART has one dot tile and one mapped result tile. The previous
// result remains in SCRATCH while the next halo overwrites shared w.
// packFirst selects which independent transfer to issue first. Always
// drain the previous byte store before reusing its buffer for the next
// FPU command. cnn.m fences and signals completion for the whole slice.

#include "../../../base/ztalib.h"
#include "cnn.h"
#include "cnn_dw.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[2*NUM_PCORE*16*8];
    float scale[2*NUM_PCORE*16*8];
    float bias[2*NUM_PCORE*16*8];
    int16_t scaled[2*NUM_PCORE*16*8];
} DepthScratch;

// One result uses 14 bytes (dot, scale, bias, scaled). A complete
// four-core tile uses 4 * 16 * 2 * 8 * 14 = 14336 bytes per HART.
// No room here for an implicit CONCURRENT staging buffer of arbitrary
// size. A future one must be disjoint from these four live regions.
// Eight cores need 28672 bytes. Keep one issuer and the full SRAM there.
_Static_assert(sizeof(DepthScratch)<=(NUM_PCORE==4 ? SRAM_SIZE/2 : SRAM_SIZE),
               "depthwise scratch overflow");
_Static_assert(sizeof(zta_pcore_img)<=16384,"depthwise program exceeds PCORE RAM");

typedef struct {
    const CnnConv *p;
    const int8_t *src;
    int8_t *dst;
    int first,end;
} DwJob;

static void depthHart(void *data,int pid) {
    const DwJob *job=(const DwJob *)data;
    const CnnConv *p=job->p;
    const int8_t *src=job->src;
    int8_t *dst=job->dst;
    int first=job->first,end=job->end;
    const int h=p->size, co=p->co, k=p->k, st=p->stride, out=h/st;
    // Choose from geometry only. On a 14x14 output the 14x2 tile needs
    // seven launches vs eight for 8x4. At 28x28 a 7x4 tile keeps more
    // adjacent windows in the same halo than a long 14x2 strip. Fourteen
    // threads suffice for full issue. Carry that exact count through
    // coefficients, PACK32, FPU and writeback, or the next core is shifted.
    // Widths divisible by eight can already use complete 8x4 tiles.
    const int compact=NUM_PCORE==4 && k!=7 && out%7==0 && out%8!=0;
    const int single=k==5 && st==2;
    const int wide=compact && k==5 && st==1 && out%14==0;
    // The 5x6 layout covers a 10x10 map in four tiles. It uses 15 threads
    // per plane at writeback. The old program repeats thread zero in slot 15.
    const int five=out==10 && k!=5;
    const int nt=compact ? 14 : 16, lastT=five ? 14 : nt-1;
    const int multi=single ? 1 : 2;
    const int rows=five ? 6 : (wide || (compact && single)) ? 2 : 4;
    const int cols=wide ? 14 : compact ? 7 : single ? 4 : five ? 5 : 8;
    const int tw=(cols-1)*st+k, th=(rows-1)*st+k, taps=k*k;
    int setup,mac;
    if(wide) {
        setup= $dw::init_flat5;
        mac= $dw::flat5;
    } else if(compact && k==5) {
        setup=single ? $dw::init_short_down5 : $dw::init_short5;
        mac=single ? $dw::short_down5 : $dw::short5;
    } else if(compact) {
        setup=st==2 ? $dw::init_short_down3 : $dw::init_short3;
        mac=st==2 ? $dw::short_down3 : $dw::short3;
    } else if(k==5) {
        setup=single ? $dw::init_five_down : $dw::init_five;
        mac=single ? $dw::five_down : $dw::five;
    } else if(five) {
        setup=k==7 ? $dw::init_seven5 : st==2 ? $dw::init_down5 : $dw::init_three5;
        mac=k==7 ? $dw::seven5 : st==2 ? $dw::down5 : $dw::three5;
    } else {
        setup=k==7 ? $dw::init_seven8 : st==2 ? $dw::init_down8 : $dw::init_three8;
        mac=k==7 ? $dw::seven8 : st==2 ? $dw::down8 : $dw::three8;
    }
    const int zero=p->zero;
    const uint32_t input=(uint32_t)src,output=(uint32_t)dst,weights=(uint32_t)p->weight;
    DepthScratch *s=(DepthScratch *)(pid*(SRAM_SIZE/2));
    // Alternate channel groups so each filter, bias and scale is loaded
    // once. For a single group split whole bands of rows instead. MEM
    // clips each HART at its exclusive end even on partial graph slices.
    int firstC=0,stepC=NUM_PCORE*8;
    if(NUM_PCORE==4) {
        if(co>stepC) {
            firstC=pid*stepC;
            stepC*=2;
        } else {
            int band=(co<=16 ? 32/co : 1)*rows;
            int mid=first+((end-first+2*band-1)/(2*band))*band;
            if(pid) first=mid;
            else if(mid<end) end=mid;
            if(first>=end) return;
        }
    }
    for(int c=firstC;c<co;c+=stepC) {
        int nc=(co-c)/8;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        // A weight group of 8 or 16 channels leaves 3 or 2 cores free.
        // Broadcast the coefficients to replicas along Y. Each replica
        // reads its own halo. Output order is replica, pixel, core, lane.
        // For 24 remaining channels only three cores supply data. With
        // interleaved groups keep all four in EXE_LOCKSTEP, just as in
        // point.m. Changing the launch width under the other HART caused
        // mismatches in the four-core RTL test. Never fetch a fourth
        // group from DDR or include its unspecified values in PACK32.
        const int repeat=(NUM_PCORE==4 && nc<=2) ? 4/nc : 1;
        const int dataCores=nc*repeat;
        const int execCores=(NUM_PCORE==4 && co>NUM_PCORE*8)?NUM_PCORE:dataCores;
        int n=nc*8, count=dataCores*nt*8*multi, width=(co|n)&-(co|n);
        // Both the pixel pitch and group length must divide into whole spans.
        // For an 80-byte pitch, split 32 channels into two aligned 16-byte beats.
        int start=c/width,stop=(c+n)/width-1;
        // Each HART has its own tensor descriptors. Prepare both sets
        // before HART 0 uploads the single shared program and SPU map.
        // An earlier launch left the DP waiting for the second issuer.
        // The first copy uses a cached input destination on every tile.
        > $scd := DTYPE(INT16)PCORE(nc,repeat)[:][*].dw::w[0:1][:];
        > $scs := DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
        > $bid := DTYPE(INT16)PCORE(nc,repeat)[:][*].dw::w[2:3][:];
        > $bis := DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
        > $wd := DTYPE(INT8)PCORE(nc,repeat)[:][*].dw::w[0:taps-1][:];
        > $xd := DTYPE(INT8) FOR(T=taps:taps+tw*th-1) FOR(J=0:nc-1) PCORE(nc,repeat)[J][0].dw::w[T][:];
        if(NUM_PCORE==4 && c==firstC) { ztaTaskYield(); }
        if(!pid && !c) {
            ztaInitPcore(zta_pcore_img);
            // scaled is dead before the first MAC. Borrow its first
            // 2 KiB to stage the shared maps without touching bias.
            ztaInitFpuStream(p->spu,(uint32_t)s->scaled);
        }
        > $scd <= $scs;
        > $bid <= $bis;
        > EXE_LOCKSTEP(setup,execCores,nt);
        > EXE_LOCKSTEP(dw::scale,execCores,nt);
        > DTYPE(INT16)SCRATCH((uint32_t)s->scale,2*count)[:] <= DTYPE(INT16)PCORE(dataCores)[:].THREAD[0:nt-1].dw::x[0:2*multi-1][:];
        > EXE_LOCKSTEP(dw::bias,execCores,nt);
        // Flatten consecutive [tap][8] groups. A separate read for each
        // eight-byte vector would fetch the same 128-bit beat twice.
        > $wd <= DTYPE(INT8)MEM(weights,co*taps/width,width)[start*taps:(stop+1)*taps-1][:];
        > DTYPE(INT16)SCRATCH((uint32_t)s->bias,2*count)[:] <= DTYPE(INT16)PCORE(dataCores)[:].THREAD[0:nt-1].dw::x[0:2*multi-1][:];
        // Each output channel has its own FP32 scale and bias. There are
        // n pairs per group, independent of the pixel coordinates. Replicate
        // once in PACK32 order, then reuse those arrays for all tiles. The
        // FPU still streams 8 coefficient bytes per accumulator from SRAM.
        // A scalar pair would apply one channel's parameters to all lanes.
        // Repeating short 8-element FPU commands took longer in HW-sim.
        //
        // A wide halo leaves time to export the next dots before the
        // previous store. Use the same order for stride-two 3x3.
        // Short stride-one 3x3 tiles issue the store first. With mapped
        // output, 224 camera depthwise time fell from 629768 to 569587 clocks.
        const int packFirst=(k==5 || (k==3 && st==2));
        int row=first,col=0,pr=-1,pc=0;
        for(;;) {
            if(row<end) {
                int y=row*st-k/2,x=col*st-k/2;
                > $xd <= PAD(zero) DTYPE(INT8)MEM(input,h,h,co/width,width)[y:y+th-1][x:x+tw-1][start:stop][:];
                for(int i=1;i<repeat;i++) {
                    int y1=y+i*rows*st;
                    > DTYPE(INT8) FOR(T=taps:taps+tw*th-1) FOR(J=0:nc-1) PCORE(nc,repeat)[J][i].dw::w[T][:] <=
                    > PAD(zero) DTYPE(INT8)MEM(input,h,h,co/width,width)[y1:y1+th-1][x:x+tw-1][start:stop][:];
                }
                // Each MAC finishes with ACC_LO/HI into x. Yield here so
                // the other HART can issue its independent transfer.
                > EXE_LOCKSTEP(mac,execCores,nt);
                if(NUM_PCORE==4) { ztaTaskYield(); }
                if(packFirst) {
                    > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*dataCores,nt*8,2)[:][:][:] <=
                    > PACK32 DTYPE(INT16)PCORE(dataCores)[:].THREAD[0:nt-1].dw::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
                }
            }
            if(pr>=0) {
                // The two-sum order differs for the vertical and horizontal
                // windows. Preserve [group][replica][thread][pixel][lane]
                // in SRAM and permute only the read loops for NHWC. The
                // DP waits for the mapped result on this VM automatically.
                uint32_t q=(uint32_t)s->scaled;
                if(five || compact) {
                    > DTYPE(INT8)MEM(output,end,out,co/width,width)[pr:pr+rows*repeat-1][pc:pc+cols-1][start:stop][:] <=
                    > DTYPE(INT8) FOR(P=0:repeat-1) FOR(A=0:multi-1) FOR(T=0:lastT) FOR(J=0:nc-1) FOR(L=0:7)
                    > SCRATCH(q,nc,repeat,nt,multi,8)[J][P][T][A][L];
                } else {
                    > DTYPE(INT8)MEM(output,end,out,co/width,width)[pr:pr+rows*repeat-1][pc:pc+cols-1][start:stop][:] <=
                    > DTYPE(INT8) FOR(P=0:repeat-1) FOR(T=0:15) FOR(A=0:multi-1) FOR(J=0:nc-1) FOR(L=0:7)
                    > SCRATCH(q,nc,repeat,nt,multi,8)[J][P][T][A][L];
                }
            }
            // There is one extra pass to drain the last store. In the
            // one-tile case it is the only write to the output tensor.
            if(row>=end) break;
            if(!packFirst) {
                > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*dataCores,nt*8,2)[:][:][:] <=
                > PACK32 DTYPE(INT16)PCORE(dataCores)[:].THREAD[0:nt-1].dw::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
            }
            > REMAP(0) FPU.V.MAC(N=count,y=(int8 *)s->scaled,A=(float *)s->bias,x1=(int32 *)s->dot,x2=(float *)s->scale);
            // A yield changes issuers. It supplies no memory ordering.
            // Recheck placement after changing either transfer order or
            // the .p epilogue. Here the second yield helps 3x3 but can
            // delay the next 5x5 input until the other HART drains.
            if(NUM_PCORE==4 && k==3) { ztaTaskYield(); }
            pr=row;
            pc=col;
            col+=cols;
            if(col>=out) {
                col=0;
                row+=rows*repeat;
            }
        }
    }
}

void cnnDepthwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end) {
    // cnn.m owns the final whole-job BARRIER and completion indication.
    DwJob job={p,src,dst,first,end};
    if(NUM_PCORE==4)
        ztaDualHartExecute(depthHart,&job);
    else
        depthHart(&job,0);
}
