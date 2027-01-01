// SPDX-License-Identifier: Apache-2.0
#include "tests/test.h"
#include "../kernels/route.h"
#include "../../color/kernels/color.h"
#include <string.h>

namespace {
alignas(4096) int8_t a[8192], b[8192], dst[8192], tmp[8192];
alignas(4096) int16_t table[513];
alignas(4096) int16_t clip[257];
alignas(16) CnnAdd coeff;
// Fill the destination and guard bytes with a sentinel before issuing DMA.
void init() {
    memset(dst,0x55,sizeof(dst));
    FLUSH_DATA_CACHE();
}
// Drain before comparing the destination guard bytes. A late store must be visible to
// the test.
void done(int code,int bytes) {
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for(int j=bytes;j<bytes+32;j++)
        if(dst[j]!=0x55) test_fail(code*100000+j,0x55,dst[j]);
}
// Report the first mismatching byte with its case number for GDB.
void check(int code,int i,int val) {
    if(dst[i]!=val) test_fail(code*100000+i,val,dst[i]);
}
}

// Exercise strided copies, signed requantization and clipped tails that aligned
// square fixtures would miss.
void testCnnMove() {
    for(int i=0;i<4096;i++) {
        a[i]=(int8_t)(i*13+i/127);
        b[i]=(int8_t)(i*3-37+i/256);
    }
    const int z=-117, zo=-109, mul=34701;
    cnnRouteTable(table,mul,z,zo);
    CnnRoute branches[]={{a,32,16,16,table},{b,16,0,16,0}};
    init();
    kernel_cnn_move(ztaGetNextJobId(0),branches,2,80,32,dst);
    done(1,2560);
    for(int i=0;i<80;i++) for(int c=0;c<16;c++) {
        check(1,i*32+c,cnnCode(a[i*32+16+c],mul,z,zo));
        check(1,i*32+16+c,b[i*16+c]);
    }
    // Channel 128 of a 192-channel concat crosses a page in pixel 21
    // unless the two-dimensional store respects the common alignment.
    CnnRoute neck[]={{a,128,0,128,0},{b,64,0,64,table}};
    init();
    kernel_cnn_move(ztaGetNextJobId(0),neck,2,25,192,dst);
    done(9,4800);
    for(int i=0;i<4800;i++) {
        int c=i%192, j=i/192;
        check(9,i,c<128?a[128*j+c]:cnnCode(b[64*j+c-128],mul,z,zo));
    }
    CnnRoute val[]={{a,256,64,64,0},{a,256,192,64,0}};
    init();
    kernel_cnn_move(ztaGetNextJobId(0),val,2,10,128,dst);
    done(2,1280);
    for(int i=0;i<1280;i++) check(2,i,a[i/64*128+64+i%64]);
    CnnRoute up={a,128,0,128,0};
    init();
    kernel_cnn_up(ztaGetNextJobId(0),&up,1,10,dst);
    done(3,5120);
    for(int i=0;i<5120;i++) check(3,i,a[i/256%10*128+i%128]);
    const int mx=51713,my=20605;
    cnnClipTable(clip);
    coeff=cnnAdd(15,-30,mx,my,12);
    init();
    // Leave eight lanes unused in the final core. An unclipped
    // 128-byte store here corrupts the following live allocation.
    kernel_cnn_add(ztaGetNextJobId(0),&coeff,clip,632,a,b,dst);
    done(4,632);
    for(int i=0;i<632;i++) {
        int q=(((a[i]-15)*mx+(b[i]+30)*my+16384)>>15)+12;
        check(4,i,q < -128?-128:q>127?127:q);
    }
    // A signed border and a partial core group exercise PAD and tails.
    for(int i=0;i<6*6*128;i++) a[i]=(int8_t)((i*57+i/128*19)%105-128);
    init();
    kernel_cnn_pool(ztaGetNextJobId(0),6,a,tmp,dst,table);
    done(5,6*6*128);
    for(int y=0;y<6;y++) for(int x=0;x<6;x++) for(int c=0;c<128;c++) {
        int best=-128;
        for(int v=y-2;v<=y+2;v++) if(v>=0&&v<6)
            for(int u=x-2;u<=x+2;u++) if(u>=0&&u<6) {
                int q=a[(v*6+u)*128+c];
                if(q>best) best=q;
            }
        check(5,(y*6+x)*128+c,cnnCode(best,mul,z,zo));
    }
    init();
    kernel_cnn_yolo_max(ztaGetNextJobId(0),a,dst,4480);
    done(6,560);
    for(int i=0;i<560;i++) {
        int best=-128;
        for(int k=0;k<8;k++) {
            int q=a[i/8*64+k*8+i%8];
            if(q>best) best=q;
        }
        check(6,i,best);
    }
    cnnPackTable(table);
    init();
    kernel_cnn_pack(ztaGetNextJobId(0),(const uint8_t *)b,dst,1024,table);
    done(7,3072);
    for(int i=0;i<3072;i++) check(7,i,(uint8_t)b[i%3*1024+i/3]-128);
    // Full-width RGB identity path. Exercise a 4 KiB tile and its tail.
    init();
    kernel_copy_exe(ztaGetNextJobId(0),(uint32_t)a,(uint32_t)dst,128,12,
                    kChannelFmtInterleave,kChannelColorRGB,kChannelFmtInterleave,
                    kChannelColorRGB,128,12,0,0,0,0,128,12,0);
    done(8,4608);
    for(int i=0;i<4608;i++) check(8,i,a[i]);
    // Camera and display come from separate heap allocations.
    init();
    kernel_copy_exe(ztaGetNextJobId(0),(uint32_t)(a+40),(uint32_t)(dst+16),128,11,
                    kChannelFmtInterleave,kChannelColorRGB,kChannelFmtInterleave,
                    kChannelColorRGB,128,11,0,0,0,0,128,11,0);
    done(10,4240);
    for(int i=0;i<4240;i++) check(10,i,i<16?0x55:a[40+i-16]);
}
