// SPDX-License-Identifier: Apache-2.0
#include "tests/test.h"
#include "../kernels/cnn.h"
#include "../kernels/route.h"
#include <string.h>
#include <initializer_list>

namespace {
alignas(4096) int8_t src[9*576], dst[1024], gate[64];
alignas(4096) int16_t maps[1025];
alignas(4096) float scale[520],bias[520];
alignas(4096) int8_t w[32*520];

void start() {
    memset(dst,0x55,sizeof(dst));
    FLUSH_DATA_CACHE();
}
void check(int id,int i,int expected) {
    if(dst[i]!=expected) test_fail(id*100000+i,expected,dst[i]);
}
void drain(int id,int bytes) {
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for(int i=bytes;i<bytes+32;i++) check(id,i,0x55);
}
int rounded(int v,int divisor,int z) {
    int y=(v+(v<0?-divisor/2:divisor/2))/divisor+z;
    return y< -128?-128:y>127?127:y;
}
}

// Keep this independent of weights and nonlinear calibration. The
// 144 channels form 64+64+16 on eight cores. The last 4 pixels of
// the first group and the first 16 of the last group share a HART.
// Every gated byte must be 32. Seeing 64 instead at pixel 194
// means a register was reused before the old store finished.
void testCnnGateDrain() {
    constexpr int channels=144,pixels=196,bytes=channels*pixels;
    alignas(4096) static int8_t x[bytes], y[bytes+32], factors[channels];
    CnnChannel mul={pixels,channels,0,-128,0,1.f/128};
    cnnClipTable(maps);
    memset(x,64,bytes);
    memset(y,0x55,sizeof(y));
    FLUSH_DATA_CACHE();
    kernel_cnn_channel(ztaGetNextJobId(0),&mul,x,factors,y,maps);
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    memset(x,32,bytes);
    if(memcmp(x,y,bytes)) {
        for(int i=0;i<bytes;i++) if(y[i]!=32) test_fail(40600000+i,32,y[i]);
    }
    for(int i=0;i<32;i++) if(y[bytes+i]!=0x55) test_fail(40600000+bytes+i,0x55,y[bytes+i]);
}

// Distinct maps detect both an unsigned/signed input mistake and a
// plane permutation. A full ramp also straddles the signed-byte boundary.
void testCnnChannel() {
    testCnnGateDrain();
    cnnPackTable(maps);
    maps[0]=3;
    for(int i=0;i<128;i++) {
        maps[257+2*i]=-32;
        maps[258+2*i]=i<8?127-i*32:0;
        maps[513+2*i]=0;
        maps[514+2*i]=-7;
    }
    // An ordinary shared allocation can be eight bytes short of a
    // page boundary. Test both alignments with --strict-axi. The
    // answers are identical even when a controller accepts a bad burst.
    for(int off : {0,4096-8}) {
        for(int i=0;i<768;i++) src[off+i]=int8_t(i);
        start();
        kernel_cnn_rgb(ztaGetNextJobId(0),(const uint8_t*)src+off,dst,256,maps);
        drain(400,768);
        for(int i=0;i<256;i++) {
            check(400,i*3,i-128);
            check(400,i*3+1,127-i);
            check(400,i*3+2,-7);
        }
    }

    cnnClipTable(maps);
    // Nine samples force seven padded slots. Filling them with a byte
    // zero would bias every mean because the quantized zero is -9.
    for(int i=0;i<9*576;i++) src[i]=int8_t(i*31+i/17);
    // The large case crosses the boundary between HARTs.
    for(int channels : {16,576}) {
        CnnChannel mean={9,channels,-9,0,3,0.25f};
        start();
        kernel_cnn_channel(ztaGetNextJobId(0),&mean,src,nullptr,dst,maps);
        drain(401,channels);
        for(int i=0;i<channels;i++) {
            int sum=0;
            for(int j=0;j<9;j++) sum+=src[j*channels+i]+9;
            check(401,i,rounded(sum,8,3));
        }
    }
    // Exercise the 16-way spatial merge at its exact INT16 limit
    // (-128 * 256) as well as a tail that must pad with raw zero.
    // Use a nonzero offset to distinguish merging raw from centered
    // sums. Alternate signs across channels to expose lane swaps.
    alignas(4096) static int8_t narrow[4096*8];
    for(int i=0;i<4096*8;i++) narrow[i]=(i&1)?127:-128;
    for(int pixels : {129,4096}) {
        CnnChannel mean={pixels,8,-120,0,-20,1.f/2048};
        start();
        kernel_cnn_channel(ztaGetNextJobId(0),&mean,narrow,nullptr,dst,maps);
        drain(405,8);
        for(int c=0;c<8;c++)
            check(405,c,rounded(pixels*(narrow[c]+120),4096,-20));
    }
    // Both HARTs, a final partial tile, the full unsigned gate range,
    // and signed half ties. Powers of two avoid FPU tolerance questions.
    for(int i=0;i<40;i++) gate[i]=i%3==0?-128:i%3==1?127:0;
    // A single group splits by pixel tiles. Two groups split by
    // channels. Both end with a single live pixel in the last tile.
    for(int channels : {8,16,40}) {
        int pixels=channels==8?65:channels==16?49:17;
        CnnChannel mul={pixels,channels,-9,-128,-4,1.f/128};
        start();
        kernel_cnn_channel(ztaGetNextJobId(0),&mul,src,gate,dst,maps);
        drain(402,pixels*channels);
        for(int i=0;i<pixels*channels;i++)
            check(402,i,rounded((src[i]+9)*(gate[i%channels]+128),256,-4));
    }

    // Two input strips and a short last output tile on HART 1.
    // Index by strip first, independent of the converter. This also
    // catches losing the high accumulator half for negative values.
    cnnClipTable(maps);
    for(int i=0;i<24;i++) src[i]=i-13;
    memset(w,0,sizeof(w));
    for(int c=0;c<520;c++) {
        int i=c%24;
        w[(i/16*65+c/8)*128+(i%16/2)*16+2*(c%8)+i%2]=(c&2)?-1:1;
        scale[c]=1+(c&1);
        bias[c]=c%7-3;
    }
    CnnConv p={1,24,520,1,1,0,-9,w,scale,bias,maps,1};
    start();
    kernel_cnn_conv(ztaGetNextJobId(0),&p,src,dst,0,1);
    drain(403,520);
    for(int c=0;c<520;c++)
        check(403,c,src[c%24]*((c&2)?-1:1)*(1+(c&1))+c%7-3);

    // Four different REMAPs for two output cores. A center tap on the
    // green component tests both halves of the packed RGB ingress. Only
    // two rows are requested, all remaining bytes must stay untouched.
    maps[0]=4;
    for(int m=0;m<4;m++) for(int i=0;i<128;i++) {
        maps[1+256*m+2*i]=32;
        maps[2+256*m+2*i]=(i<64?i:i-128)*32+7*m;
    }
    for(int i=0;i<32*32*3;i++) src[i]=i%31-15;
    memset(w,0,16*9*16);
    for(int c=0;c<16;c++) {
        w[(c/8*9+4)*128+2*(c%8)+1]=1;
        scale[c]=1;
        bias[c]=0;
    }
    CnnConv stem={32,3,16,3,2,0,-14,w,scale,bias,maps,1};
    start();
    kernel_cnn_conv(ztaGetNextJobId(0),&stem,src,dst,0,2);
    drain(404,512);
    for(int i=0;i<512;i++) {
        int pixel=2*(i/256*32+i/16%16);
        check(404,i,src[pixel*3+1]+7*(i%16/4));
    }

    // Change from four curves to a single detector curve, then back,
    // at the SAME bundle address. Each call must reload its own maps.
    // Compare with the scalar filter on two separate one-row slices.
    // The previous row and the unused suffix must survive every drain.
    // A negative slope and fractional bias catch a second activation or
    // rounding in place of the FPU's signed truncation.
    alignas(16) static int8_t reference[sizeof(dst)];
    for(int count : {1,4}) {
        stem.extended=count==4;
        maps[0]=count;
        for(int i=0;i<128;i++) {
            int base=(i<64?i:i-128)*32;
            maps[1+2*i]=count==1?-32:32;
            maps[2+2*i]=count==1?11-base:base-5;
        }
        for(int c=0;c<16;c++) {
            scale[c]=(c&1)?-1.5f:1.5f;
            bias[c]=(c&2)?0.75f:-0.75f;
        }
        memset(reference,0x55,sizeof(reference));
        start();
        for(int r=0;r<2;r++) {
            ref_cnn_conv(&stem,src,reference,r,r+1);
            FLUSH_DATA_CACHE();
            kernel_cnn_conv(ztaGetNextJobId(0),&stem,src,dst,r,r+1);
            drain(407+count,256*(r+1));
            for(unsigned i=0;i<sizeof(dst);i++) check(407+count,i,reference[i]);
        }
    }
}
