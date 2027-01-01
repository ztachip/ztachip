// SPDX-License-Identifier: Apache-2.0
// Packed depthwise schedule. The dispatcher in cnn.m selects this path
// for complete 64-channel groups at selected 3x3 geometries. See cnn_dw.m
// for the single-channel-per-lane path. Here one core processes sixteen
// channels and one thread processes a pixel. Adjacent bytes represent
// independent filters, so use a separate accumulator and scale for each.
//
// This path needs the INT16 FPU results back on PCORE. Remap each value
// before joining the two bytes in dw::pack. Preserve the barrier before
// pack and the last store after the tile loop runs out of input. Loading
// a new halo is safe while a and b hold the next sums. Do not overwrite
// the x registers with those sums until the prior pair has been stored.

#include "../../../base/ztalib.h"
#include "cnn.h"
#include "cnn_dwp.p.img"

>DECLARE_MODULE;

typedef struct {
    int32_t dot[2*NUM_PCORE*16*8];
    float scale[2*NUM_PCORE*16*8];
    float bias[2*NUM_PCORE*16*8];
    int16_t scaled[2*NUM_PCORE*16*8];
} DepthScratch;

// This kernel has one issuer and one scratch base at address zero.
// Eight cores x 16 threads x 2 results x 8 lanes x 14 bytes = 28672.
// Both halves belong to this job until its final barrier. Introducing a
// second HART here requires smaller tiles or a different scratch layout.
_Static_assert(sizeof(DepthScratch)<=SRAM_SIZE,"depthwise scratch overflow");
_Static_assert(sizeof(zta_pcore_img)<=16384,"depthwise program exceeds PCORE RAM");

// Gen1 320, layers 023/036/094/118 took 2523 us together. Across all
// 13 depthwise layers, shape selection and wider tiles reduced the Gen1
// Verilator time from 34.928 to 7.937 ms. Only these four use packing.
// Full 64-channel groups amortize the extra work of rejoining output pairs.
void cnnPackedDepthwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end) {
    const int h=p->size, co=p->co, k=p->k, st=p->stride, out=h/st;
    const int multi=2, rows=4, cols=4;
    const int tw=(cols-1)*st+k, th=(rows-1)*st+k, taps=k*k;
    const int setup=k==7 ? $dw::step7 : st==2 ? $dw::step2 : $dw::step1;
    const int mac=k==7 ? $dw::seven : st==2 ? $dw::down : $dw::three;
    // A 4x4 tile needs (3*stride + k) input positions on each axis.
    // PAD fills a whole INT16 word, so both bytes must contain the zero point.
    const int zero=(uint8_t)p->zero*0x101;
    const uint32_t input=(uint32_t)src,output=(uint32_t)dst,weights=(uint32_t)p->weight;
    DepthScratch *s=(DepthScratch *)0;
    for(int c=0;c<co;c+=NUM_PCORE*16) {
        int nc=(co-c)/16;
        if(nc>NUM_PCORE) nc=NUM_PCORE;
        int n=nc*16, count=nc*128*multi, width=(co|n)&-(co|n);
        int start=c/width,stop=(c+n)/width-1;
        // Deinterleave parameters into even and odd vectors once per
        // group, then reuse the same space for all taps. Each pair of
        // consecutive 8-channel filter blocks supplies one PCORE.
        > $scd := DTYPE(INT16) FOR(J=0:nc-1) FOR(L=0:7) FOR(A=0:1) PCORE(nc)[J].dw::w(12,2,8,2)[0][A][L][:];
        > $scs := DTYPE(INT16)MEM((uint32_t)p->scale,co/16,32)[c/16:c/16+nc-1][:];
        > $bid := DTYPE(INT16) FOR(J=0:nc-1) FOR(L=0:7) FOR(A=0:1) PCORE(nc)[J].dw::w(12,2,8,2)[1][A][L][:];
        > $bis := DTYPE(INT16)MEM((uint32_t)p->bias,co/16,32)[c/16:c/16+nc-1][:];
        > $wd := DTYPE(INT16) FOR(J=0:nc-1) FOR(A=0:1) FOR(T=0:taps-1) PCORE(nc)[J].dw::w(49,2,4)[T][A][:];
        > $xd := DTYPE(INT16) FOR(T=0:tw*th-1) FOR(J=0:nc-1) PCORE(nc)[J].dw::tile[T][:];
        int yy=first*st-k/2,xx=-k/2;
        > $xs := PAD(zero) DTYPE(INT16)MEM(input,h,h,co/width,width/2)[yy:yy+th-1][xx:xx+tw-1][start:stop][:];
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
        > $wd <= DTYPE(INT16)MEM(weights,co*taps/width,width/2)[start*taps:(stop+1)*taps-1][:];
        > DTYPE(INT16)SCRATCH((uint32_t)s->bias,2*count)[:] <= DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x[0:2*multi-1][:];
        > $xd <= $xs;
        > EXE_LOCKSTEP(mac,nc);
        int row=first,col=0,pr=-1,pc=0;
        for(;;) {
            if(row<end && pr>=0) {
                int y=row*st-k/2,x=col*st-k/2;
                > $xd <= PAD(zero) DTYPE(INT16)MEM(input,h,h,co/width,width/2)[y:y+th-1][x:x+tw-1][start:stop][:];
                > EXE_LOCKSTEP(mac,nc);
            }
            if(pr>=0) {
                // Run the SPU before packing. Applying SiLU to the joined word
                // would mix channels. Each core can now store 16 bytes per pixel.
                > REMAP(0) DTYPE(INT16)PCORE(nc)[:].THREAD[:].dw::x[0:multi-1][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->scaled,count)[:];
                > BARRIER;
                > EXE_LOCKSTEP(dw::pack,nc);
                > DTYPE(INT16)MEM(output,end,out,co/width,width/2)[pr:pr+rows-1][pc:pc+cols-1][start:stop][:] <=
                > DTYPE(INT16) FOR(T=0:15) FOR(J=0:nc-1) PCORE(nc)[J].THREAD[T].dw::x[0][:];
            }
            if(row>=end) break;
            // Keep the next sums in a and b until writeback has drained.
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
