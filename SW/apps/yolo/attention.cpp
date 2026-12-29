// SPDX-License-Identifier: Apache-2.0
#include "attention.h"
#include "kernels/move.h"
#include "../../hal/hal.h"
#include "../../base/util.h"
#include "../llm/kernels/llm_m.h"
#include <math.h>
#include <string.h>

#ifdef ZTA_SIM
// Independent reference for the 320 detector. Use the same integer
// numerator and denominator, with the system exponential on the PC.
// PC reference. Sum the same rounded weights used for the numerator. Normalizing with
// unrounded probabilities changes the INT8 output.
static void referenceRowPair(const YoloAttention &a,int head,int first) {
    const int8_t *src=a.input+head*128;
    for(int i=first;i<first+20;i++) {
        int32_t dot[100], peak=INT32_MIN;
        const int8_t *q=src+256*i;
        for(int j=0;j<100;j++) {
            const int8_t *k=src+256*j+32;
            int sum=0;
            for(int d=0;d<32;d++) sum+=(q[d]-a.inputZero)*k[d];
            dot[j]=sum;
            if(sum>peak) peak=sum;
        }
        int32_t denom=0, weighted[64]={};
        for(int j=0;j<100;j++) {
            int w=(int)(32767.0*exp(double(dot[j]-peak)*a.scales.score)+0.5);
            denom+=w;
            for(int c=0;c<64;c++) weighted[c]+=w*src[j*256+64+c];
        }
        for(int c=0;c<64;c++) {
            double value=(double(weighted[c])/denom-a.inputZero)*a.scales.twiceRatio*0.5;
            int v=(int)round(value)+a.outputZero;
            a.output[i*128+head*64+c]=(int8_t)(v>127?127:v< -128?-128:v);
        }
    }
}
#endif

// Gen1 320 board total for PSA layer 055, both heads / 10 calls, 3415 us.
// The earlier board BF16 path took 24280 us over 20 calls. On the 10x10 grid, use the
// two harts for adjacent rows and wait once after the pair so both can share the K
// page.
void YoloAttention::run(int step) const {
    if(grid==10) {
        int head=step/5, first=20*(step%5);
#ifdef ZTA_SIM
        referenceRowPair(*this,head,first);
#else
        kernel_yolo_psa(input+head*128,first,inputZero,scales.score,scales.negativeZero,
                        scales.twiceRatio,(int8_t *)workspace,clip,outputZero,
                        output+first*128+head*64);
        kernel_llm_done();
#endif
        return;
    }
    const int count=grid*grid, padded=(count+7)&~7;
    const int head=step/grid, first=(step%grid)*grid;
    // The first page holds one score vector and up to 20 value rows.
    // Each packed QKV token has a 256-byte stride.
    auto *scores=(float16_t *)workspace;
    auto *result=scores+512;
    auto *qkv=scores+2048;
    if(first==0) {
        memset(scores+count,0,(padded-count)*sizeof(float16_t));
#ifdef ZTA_SIM
        // Center before casting. Every integer in [-255,255] is exact
        // in BF16. Keep scales outside the inner loops.
        float16_t table[256];
        for(int j=0;j<256;j++) table[j]=F2BF(float(j-128-inputZero));
        for(int j=0;j<count;j++) {
            const int8_t *src=input+j*256+head*128;
            for(int c=0;c<128;c++) qkv[j*128+c]=table[src[c]+128];
        }
        // Dot-product 2 reduces groups of eight. The 10x10 grid needs
        // four extra zero probabilities and values, excluded from softmax.
        memset(qkv+count*128,0,(padded-count)*128*sizeof(float16_t));
        FLUSH_DATA_CACHE();
#else
        FLUSH_DATA_CACHE();
        kernel_yolo_qkv(input,count,padded,head,inputZero,(uint16_t *)qkv);
#endif
    }
    const float scale=scales.score; // 1/sqrt(32)
    for(int q=0;q<grid;q++) {
        kernel_llm_dot_product_exe(-1,32,count,qkv+(first+q)*128,qkv+32,128,scores,scale);
        kernel_llm_softmax_exe(scores,count);
        kernel_llm_dot_product2_exe(-1,64,padded,scores,qkv+64,128,result+64*q);
    }
    const float ratio=scales.twiceRatio*0.5f;
#ifdef ZTA_SIM
    kernel_llm_done();
    FLUSH_DATA_CACHE();
    for(int q=0;q<grid;q++) {
        int8_t *dst=output+(first+q)*128+head*64;
        for(int c=0;c<64;c++) {
            int v=(int)roundf(BF2F(result[q*64+c])*ratio)+outputZero;
            dst[c]=(int8_t)(v>127?127:v < -128?-128:v);
        }
    }
#else
    // All transfers, including the output scatter, precede the single wait.
    kernel_yolo_result((const uint16_t *)result,grid,ratio,outputZero,clip,
                       output+first*128+head*64);
    kernel_llm_done();
#endif
}
