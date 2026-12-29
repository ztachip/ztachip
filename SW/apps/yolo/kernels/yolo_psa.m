// SPDX-License-Identifier: Apache-2.0
#include "../../../base/ztalib.h"
#include "move.h"
#include "../../llm/kernels/llm_m.h"
#include "yolo_psa.p.img"

>DECLARE_MODULE;

// One hart uses 12288 bytes for logits and temporary values plus 2080
// bytes for 10 x 104 INT16 weights. Two 14368-byte regions fit in SCRATCH.
// Reuse the logits only after all ten rows of weights have been produced.
typedef struct {
    union {
        struct {
            int32_t dot[10][128];
            float score[10][128], temp[512];
        } logits;
        struct {
            int32_t part[10][64], mass[12];
            float denom[12], inv[12], tmp[12], centered[10][64];
            int16_t scaled[10][64];
        } values;
    };
    int16_t weights[10][104];
} PsaScratch;

_Static_assert(sizeof(PsaScratch)<=SRAM_SIZE/2,"PSA scratch overflow");
_Static_assert(sizeof(zta_pcore_img)<=4096,"PSA program must fit in one page");

typedef struct {
    const int8_t *input;
    int first,zx;
    float scale,shift,twice;
    int8_t *keys;
    const int16_t *clip;
    int zy;
    int8_t *out;
} PsaJob;

// Gen1 320 layer 055 took 3415 us for both heads across ten calls.
// Each hart handles ten queries. Keep the weights in SCRATCH while both
// 32-channel V groups use them. This avoids writing a 100x100 score matrix
// to DDR and lets one hart score keys while the other runs FPU exponentials.
static void psaRows(void *args,int pid) {
    const PsaJob *job=(const PsaJob *)args;
    PsaScratch *s=(PsaScratch *)(pid*(SRAM_SIZE/2));
    uint32_t src=(uint32_t)job->input, keys=(uint32_t)job->keys;
    int first=job->first+10*pid, zx=job->zx, zero=job->zy;
    float scale=job->scale, shift=job->shift, twice=job->twice;
    uint32_t output=(uint32_t)job->out+1280*pid;

    > $qd := DTYPE(INT8)PCORE(4)[*].THREAD[0:9].score::q[:][:];
    > $qs := DTYPE(INT8)MEM(src,100,256)[first:first+9][0:31];
    > $kd := DTYPE(INT8) FOR(C=0:31) FOR(P=0:3) FOR(K=0:7) PCORE(4)[P].score::key[C][K];
    > $ks := DTYPE(INT8)MEM(keys,4,1024)[$][:];
    // Prepare both sets of templates before starting the FIFO stream.
    ztaTaskYield();
    if(!pid) {
        ztaInitPcore(zta_pcore_img);
        ztaInitStream((uint32_t)job->clip);
    }
    // Transpose K once per head into four 32-key blocks. These 4096
    // bytes serve five row pairs. Q and V stay in the original tensor.
    // Exclude the last 28 padded keys from the maximum and exponential.
    if(!first && !pid) {
        for(int j=0;j<128;j+=32) {
            > DTYPE(INT8)PCORE(4)[:].THREAD[0:7].score::q[:][:] <= PAD(0) DTYPE(INT8)MEM(src,100,256)[j:j+31][32:63];
            > DTYPE(INT8)MEM(keys,4096)[32*j:32*j+1023] <= LATEST SCATTER DTYPE(INT8) FOR(C=0:31) FOR(P=0:3) FOR(T=0:7) PCORE(4)[P].THREAD[T].score::q(32)[C];
            > BARRIER;
        }
    }

    // Center only Q. The contribution of a constant key offset is the
    // same for all keys and disappears when subtracting the row maximum.
    > DTYPE(INT16)PCORE(4)[*].score::zero <= INT16(zx);
    > $qd <= $qs;
    > EXE_LOCKSTEP(score::center,4);
    for(int j=0;j<128;j+=32) {
        > $kd <= $ks[j/32];
        > EXE_LOCKSTEP(score::dot,4);
        if(pid) ztaTaskYield();
        for(int p=0;p<4;p++) {
            > DTYPE(INT16)SCRATCH((uint32_t)s->logits.dot+4*(j+8*p),10,128,2)[:][0:7][:] <=
            > PACK32 DTYPE(INT16)PCORE(4)[p].THREAD[0:9].score::out[:][:];
        }
    }

    // Only 100 scores are real. The value reduction consumes groups
    // of eight, so store 104 weights with the final four zeroed. Letting
    // a padded logit enter softmax would change every normalized result.
    > DTYPE(INT16)SCRATCH((uint32_t)s->weights,10,104)[:][100:103] <= INT16(0);
    > FPU.V.MAC(N=1280,y=(float *)s->logits.score,c=(float)scale,x1=(int32 *)s->logits.dot);
    for(int q=0;q<10;q++) {
        if(!pid && q<8 && !(q&1)) ztaTaskYield();
        kernel_llm_exp100((uint32_t)s->logits.score[q],(uint32_t)s->weights[q],(uint32_t)s->logits.temp);
        if(pid && q<8 && !(q&1)) ztaTaskYield();
    }
    if(!pid) ztaTaskYield();
    for(int c=0;c<64;c+=32) {
        > DTYPE(INT8) FOR(T=0:99) FOR(P=0:3) FOR(L=0:7) PCORE(4)[P].value::v[T][L] <=
        > DTYPE(INT8)MEM(src,100,256)[:][64+c:95+c];
        > DTYPE(INT16)PCORE(4)[*].THREAD[0:9].value::p[:][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->weights,10,104)[:][0:55];
        > EXE_LOCKSTEP(value::first,4);
        if(!pid) ztaTaskYield();
        > DTYPE(INT16)PCORE(4)[*].THREAD[0:9].value::p[0:5][:] <= DTYPE(INT16)SCRATCH((uint32_t)s->weights,10,104)[:][56:103];
        > EXE_LOCKSTEP(value::last,4);
        if(!pid) ztaTaskYield();
        if(!c) {
            // All cores used identical weights. Export one lane of D
            // per query, with its two halves in little-endian order.
            > EXE_LOCKSTEP(value::reduce,4);
            > DTYPE(INT16)SCRATCH((uint32_t)s->values.mass,10,2)[:][:] <= DTYPE(INT16)PCORE(4)[0].THREAD[0:9].value::p[2:3][0];
        }
        for(int p=0;p<4;p++) {
            > DTYPE(INT16)SCRATCH((uint32_t)s->values.part+4*(c+8*p),10,64,2)[:][0:7][:] <=
            > PACK32 DTYPE(INT16)PCORE(4)[p].THREAD[0:9].value::p(1,2,8)[0][:][:];
        }
    }

    // Reuse one reciprocal across the 64 raw channel sums. Remove the
    // V zero point after division and truncate twice the rescaled value.
    > FPU.V.MAC(N=10,y=(float *)s->values.denom,x1=(int32 *)s->values.mass);
    kernel_llm_reciprocal10((uint32_t)s->values.denom,(uint32_t)s->values.inv,(uint32_t)s->values.tmp);
    > FPU.V.MAC(R=9,N=64,y=(float *)s->values.centered:256,A=(float)shift,x1=(int32 *)s->values.part:256,c=(float *)s->values.inv:4);
    > FPU.V.MAC(N=640,y=(int16 *)s->values.scaled,x1=(float *)s->values.centered,c=(float)twice);
    > DTYPE(INT16)PCORE(4)[*].store::zero <= INT16(zero);
    for(int i=0;i<10;i+=8) {
        int n=i?1:4;
        > DTYPE(INT16)PCORE(n)[:].THREAD[:].store::v[:] <= DTYPE(INT16)SCRATCH((uint32_t)s->values.scaled,10,64)[i:i+2*n-1][:];
        > BARRIER;
        > EXE_LOCKSTEP(store::round,n);
        > DTYPE(INT8)MEM((uint32_t)output,10,128)[i:i+2*n-1][0:63] <= REMAP(0) DTYPE(INT8)PCORE(n)[:].THREAD[:].store::v[:];
    }
}

// Gen1 320 layer 055 took 3415 us. Isolated two-head Verilator replay
// fell from 23.262 to 3.163 ms. Only the 10x10 grid has this fixed layout.
// Start each head at row zero to refresh K. The caller in attention.cpp
// waits once for both rows after this barrier using kernel_llm_done().
void kernel_yolo_psa(const int8_t *input,int first,int zx,float score,float negativeZero,
                     float twiceRatio,int8_t *keys,const int16_t *clip,int zy,int8_t *out) {
    PsaJob job={input,first,zx,score,negativeZero,twiceRatio,keys,clip,zy,out};
    ztaDualHartExecute(psaRows,&job);
    > BARRIER;
}
