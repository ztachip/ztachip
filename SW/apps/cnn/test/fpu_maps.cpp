// SPDX-License-Identifier: Apache-2.0
#include "tests/test.h"
#include "base/ztalib.h"
#include <string.h>

// Work in the existing isolated CNN kernel test. No model or image needed.
// Real generation goes through the PCORE table builder. The reference
// below computes each bin from its segment and does not call that builder.
// This tests the header skip and low/high halfword ordering as well.
extern "C" void kernel_test_fpu_maps(uint32_t, const int16_t *, const int16_t *,
                                      const int32_t *, const uint8_t *, uint8_t *);

namespace fpu_maps_test {
constexpr int Stride=128, Pairs=36, Block=Stride*Pairs, Lengths=16;
constexpr int Passes=2, PairsBytes=Passes*Lengths*Block, Payload=PairsBytes+2048+128, Guard=128;
alignas(4096) static int32_t x[Lengths]={
    -30000,-2048,-2047,-33,-32,-17,-1,0,1,15,16,17,31,32,2047,30000
};
// Keep the start of each bundle on its own page. A 128-byte guard
// preserves the transfer alignment across all 36 output slots.
alignas(4096) static int16_t table[Passes][2048];
alignas(4096) static uint8_t sentinel[Block],out[Guard+Payload+Guard];

static int16_t curve(int16_t in,void *,uint32_t m,uint32_t pass) {
    const int u=uint16_t(in)&4095;
    const int base=-69+44*int(m)+16*int(pass)+((5*(u>>5)+3*int(m))&7);
    // The builder samples the endpoints at 0 and 31. A delta of five
    // gives a stored slope of five. Alternating signs exercise rounding.
    const int delta=((m+pass)&1)?-5:5;
    return int16_t(base+delta*(u&31)/31);
}
static int mapped(int v,int m,int pass) {
    if(v < -2048) v=-2048;
    if(v > 2047) v=2047;
    const int u=(v+4096)%4096;
    const int seg=u/32, rem=u-32*seg;
    const int adjustment=((m+pass)%2?-5:5)*rem+16;
    // Signed interpolation discards the low five bits after rounding.
    const int delta=adjustment<0 ? -((-adjustment+31)/32) : adjustment/32;
    return -69+44*m+16*pass+(5*seg+3*m)%8+delta;
}
static void check(int i,uint8_t ref) {
    if(out[i]!=ref) test_fail(48500000+i,ref,out[i]);
}
void run() {
    for(unsigned p=0;p<Passes;++p) {
        ZTA_SHARED_MEM shm=ztaBuildSpuBundle(4,
            curve,(void *)0,0u,p,curve,(void *)0,1u,p,
            curve,(void *)0,2u,p,curve,(void *)0,3u,p);
        if(!shm) TEST_FAIL();
        memcpy(table[p],ZTA_SHARED_MEM_VIRTUAL(shm),1025*sizeof(int16_t));
        ztaFreeSharedMem(shm);
        if(table[p][0]!=4) TEST_FAIL();
    }
    // Different fills distinguish a missing DDR transfer from a bad lane
    // mask. Check the whole 64-byte slot even for a single mapped byte.
    memset(sentinel,0xa5,sizeof(sentinel));
    memset(out,0x3c,sizeof(out));
    FLUSH_DATA_CACHE();
    kernel_test_fpu_maps(ztaGetNextJobId(0),table[0],table[1],x,sentinel,out+Guard);
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for(int i=0;i<Guard;++i) {
        check(i,0x3c);
        check(Guard+Payload+i,0x3c);
    }
    for(int p=0;p<Passes;++p) for(int n=1;n<=Lengths;++n) {
        const int pos=Guard+(p*Lengths+n-1)*Block;
        for(int pair=0;pair<Pairs;++pair) for(int member=0;member<2;++member) {
            const int op=member?pair%6:pair/6;
            const int offset=op<4 ? (member?2:4) : 0;
            uint8_t expected[64];
            memset(expected,0xa5,sizeof(expected));
            for(int i=0;i<n;++i) {
                if(op<4) expected[offset+i]=uint8_t(mapped(x[i],op,p));
                else if(op==4) {
                    int16_t s=int16_t(x[i]);
                    memcpy(expected+2*i,&s,2);
                } else {
                    float f=float(x[i]);
                    memcpy(expected+4*i,&f,4);
                }
            }
            for(int i=0;i<64;++i) check(pos+Stride*pair+64*member+i,expected[i]);
        }
    }
    for(int h=0;h<2;h++) for(int i=0;i<64;i++) {
        uint8_t want=0xa5;
        if(i<16) want=uint8_t(mapped(x[i],2,0));
        else if(i>=30 && i<54 && (i-30)%6<5)
            want=uint8_t(mapped(x[(i-30)%6],3,0));
        check(Guard+PairsBytes+2048+h*64+i,want);
    }
    // Check both sides of the live table change in the same readback.
    // The two 8-channel groups occupy successive 512-byte ranges.
    // Each map produces a different group of four result bytes.
    for(int tile=0;tile<2;tile++) for(int group=0;group<2;group++) {
        for(int row=0;row<64;row++) for(int lane=0;lane<8;lane++) {
            const int ch=group*8+lane;
            const int i=Guard+PairsBytes+tile*1024+group*512+row*8+lane;
            check(i,uint8_t(mapped(x[ch^8],ch/4,1-tile)));
        }
    }
}
}
