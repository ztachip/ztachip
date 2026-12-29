// SPDX-License-Identifier: Apache-2.0
#include "../../../base/ztalib.h"
#include "yolo.h"
#include "yolo_dw.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[2*NUM_PCORE*16*8];
    float scale[2*NUM_PCORE*16*8];
    float bias[2*NUM_PCORE*16*8];
    int16_t scaled[2*NUM_PCORE*16*8];
} DepthScratch;

_Static_assert(sizeof(DepthScratch)<=SRAM_SIZE/2,"depthwise scratch exceeds one hart");
_Static_assert(sizeof(zta_pcore_img)<=16384,"depthwise program exceeds PCORE RAM");

// Gen1 320, nine spatial depthwise layers took 6112 us in total.
// Two pixels use the same channel and filter. Load the rectangle including
// its halo once, then reuse it across overlapping windows. This avoids the
// packed path's extra repack on the 80-channel tail and the 7x7 layer.
void yoloDepthwise(const YoloConv *p,const int8_t *src,int8_t *dst,int first,int end) {
    const int h=p->size, co=p->co, k=p->k, st=p->stride, out=h/st;
    // A 10x10 map takes 2 x 2 tiles of size 5x6, versus 2 x 3 of size 8x4.
    // Omit the duplicate thread in each plane and clip the bottom two rows.
    const int five=(out==10);
    const int multi=2, rows=five?6:4, cols=five?5:8;
    const int tw=(cols-1)*st+k, th=(rows-1)*st+k, taps=k*k;
    int setup,mac;
    if(five) {
        setup=k==7 ? $dw::init_seven5 : st==2 ? $dw::init_down5 : $dw::init_three5;
        mac=k==7 ? $dw::seven5 : st==2 ? $dw::down5 : $dw::three5;
    } else {
        setup=k==7 ? $dw::init_seven8 : st==2 ? $dw::init_down8 : $dw::init_three8;
        mac=k==7 ? $dw::seven8 : st==2 ? $dw::down8 : $dw::three8;
    }
    const int zero=p->zero;
    const uint32_t input=(uint32_t)src,output=(uint32_t)dst,weights=(uint32_t)p->weight;
    DepthScratch *s=(DepthScratch *)0;
    for(int c=0;c<co;c+=NUM_PCORE*8) {
        int nc=(co-c)/8;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        int n=nc*8, count=nc*128*multi, width=(co|n)&-(co|n);
        // Both the pixel pitch and group length must divide into whole spans.
        // For an 80-byte pitch, split 32 channels into two aligned 16-byte beats.
        int start=c/width,stop=(c+n)/width-1;
        // Compute descriptors before submitting the first command. Building
        // them after starting the program can leave the issue queue empty.
        > $scd := DTYPE(INT16)PCORE(nc)[:].dw::w[0:1][:];
        > $scs := DTYPE(INT16)MEM((uint32_t)p->scale,2*co)[2*c:2*(c+n)-1];
        > $bid := DTYPE(INT16)PCORE(nc)[:].dw::w[2:3][:];
        > $bis := DTYPE(INT16)MEM((uint32_t)p->bias,2*co)[2*c:2*(c+n)-1];
        > $wd := DTYPE(INT8)PCORE(nc)[:].dw::w[0:taps-1][:];
        > $xd := DTYPE(INT8) FOR(T=taps:taps+tw*th-1) FOR(J=0:nc-1) PCORE(nc)[J].dw::w[T][:];
        int yy=first*st-k/2,xx=-k/2;
        > $xs := PAD(zero) DTYPE(INT8)MEM(input,h,h,co/width,width)[yy:yy+th-1][xx:xx+tw-1][start:stop][:];
        if(!c) {
            ztaInitPcore(zta_pcore_img);
            ztaInitStream((uint32_t)p->spu);
        }
        > $scd <= $scs;
        > $bid <= $bis;
        > EXE_LOCKSTEP(setup,nc);
        > EXE_LOCKSTEP(dw::scale,nc);
        > DTYPE(INT16)SCRATCH((uint32_t)s->scale,2*count)[:] <= DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x[0:2*multi-1][:];
        > EXE_LOCKSTEP(dw::bias,nc);
        // Flatten consecutive [tap][8] groups. A separate read for each
        // eight-byte vector would fetch the same 128-bit beat twice.
        > $wd <= DTYPE(INT8)MEM(weights,co*taps/width,width)[start*taps:(stop+1)*taps-1][:];
        > DTYPE(INT16)SCRATCH((uint32_t)s->bias,2*count)[:] <= DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x[0:2*multi-1][:];
        > $xd <= $xs;
        > EXE_LOCKSTEP(mac,nc);
        // The first MAC is already queued. Keep the next tile's sums in
        // PCORE while the FPU consumes the previous tile in SCRATCH. Drain
        // the last store before overwriting this group's scale and bias.
        int row=first,col=0,pr=-1,pc=0;
        for(;;) {
            if(row<end && pr>=0) {
                int y=row*st-k/2,x=col*st-k/2;
                > $xd <= PAD(zero) DTYPE(INT8)MEM(input,h,h,co/width,width)[y:y+th-1][x:x+tw-1][start:stop][:];
                > EXE_LOCKSTEP(mac,nc);
            }
            if(pr>=0) {
                > DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x[0:multi-1][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
                > BARRIER;
                // Clip against end, including a partial final submission.
                // Keep channels innermost on the NHWC store in both layouts.
                if(five) {
                    > DTYPE(INT8)MEM(output,end,out,co/width,width)[pr:pr+rows-1][pc:pc+cols-1][start:stop][:] <=
                    > REMAP(0) DTYPE(INT8) FOR(A=0:1) FOR(T=0:14) FOR(J=0:nc-1) FOR(L=0:7)
                    > PCORE(nc)[J].THREAD[T].dw::x[A][L];
                } else {
                    > DTYPE(INT8)MEM(output,end,out,co/width,width)[pr:pr+rows-1][pc:pc+cols-1][start:stop][:] <=
                    > REMAP(0) DTYPE(INT8) FOR(T=0:15) FOR(A=0:multi-1) FOR(J=0:nc-1) FOR(L=0:7)
                    > PCORE(nc)[J].THREAD[T].dw::x[A][L];
                }
            }
            if(row>=end) break;
            > EXE_LOCKSTEP(dw::finish,nc);
            > DTYPE(INT16)SCRATCH((uint32_t)s->dot,multi*nc,128,2)[:][:][:] <=
            > PACK32 DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x(2,2,VECTOR_WIDTH)[0:multi-1][:][:];
            > FPU.V.MAC(N=count,y=(int16 *)s->scaled,A=(float *)s->bias,x1=(int32 *)s->dot,x2=(float *)s->scale);
            pr=row;
            pc=col;
            col+=cols;
            if(col>=out) {
                col=0;
                row+=rows;
            }
        }
    }
}
