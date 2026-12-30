// SPDX-License-Identifier: Apache-2.0
#include "tests/test.h"
#include "../kernels/cnn.h"
#include "fixtures.h"
#include "../yolo.h"
#include "../kernels/route.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// 10x10 is the non-multiple-of-eight case. Two unequal key groups
// exercise both harts. The last 4 keys must contribute, the padding must not.
alignas(4096) static unsigned char scratch[GraphNodeYolo::Psa::bytes(10)];
alignas(4096) static int8_t inputPSA[100*256];
alignas(4096) static int8_t outputPSA[100*128];

// Read the same free-running Gen1 cycle counter as the CNN scorecard.
// Unsigned subtraction handles one timer rollover between measurements.
static uint32_t cycles() {
#ifdef ZTA_VERILATOR
    // The simulated HAL stubs Time2Get(). The timer is present in the RTL.
    return *(volatile const uint32_t *)0xc0040004u;
#else
    return Time2Get();
#endif
}

volatile uint32_t yolo_attention_cycles;

// Check the two attention conversions independently of the LLM arithmetic.
// Isolate BF16 packing and signed rounding before attributing failures to attention.
static void testConvert() {
    alignas(4096) static int16_t clip[257];
    cnnClipTable(clip);
    for(int i=0;i<12*256;i++) inputPSA[i]=(int8_t)(i*7+i/256);
    uint16_t *x=(uint16_t*)scratch;
    FLUSH_DATA_CACHE();
    kernel_cnn_yolo_qkv(inputPSA,12,16,1,-9,x);
    ztaJobDone(ztaGetNextJobId(0));
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for(int j=0;j<16*128;j++) {
        float expect=j<12*128?float(inputPSA[256*(j/128)+128+j%128]+9):0.f;
        unsigned u;
        memcpy(&u,&expect,4);
        if(x[j]!=(u>>16)) test_fail(11000000+j,u>>16,x[j]);
    }
    for(int i=0;i<64*10;i++) {
        // BF16 has a unit step above 128. Keep half-step ties below it.
        int v=i-320;
        float value=(v>256 || v< -256)?float(v/2):v*0.5f;
        unsigned u;
        memcpy(&u,&value,4);
        x[i]=u>>16;
    }
    FLUSH_DATA_CACHE();
    kernel_cnn_yolo_result(x,10,1.f,3,clip,outputPSA);
    ztaJobDone(ztaGetNextJobId(0));
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for(int i=0;i<64*10;i++) {
        int v=i-320;
        int raw=(v+(v<0?-1:1))/2+3;
        if(v>256 || v< -256) raw=v/2+3;
        int q=raw < -128?-128:raw>127?127:raw;
        if(outputPSA[i/64*128+i%64]!=q) test_fail(12000000+i,q,outputPSA[i/64*128+i%64]);
    }
}

// Gen1 Verilator, FPGA standalone ELF, 125 MHz. The timed two-head fixture
// took 385942 clocks (3087.536 us). This excludes the separate clipping
// case below. The complete board layer 055 took 3415 us on camera input.
static void testAttention() {
    const int z=-9;
    alignas(4096) static int16_t clamp[257];
    cnnClipTable(clamp);
    const GraphNodeYolo::Psa layer={10,z,3,GraphNodeYolo::Psa::factors(z,0.5f,0.5f),inputPSA,outputPSA,scratch,clamp};
    for(int j=0;j<100;j++) for(int h=0;h<2;h++) {
        int8_t *p=inputPSA+j*256+h*128;
        for(int c=0;c<32;c++) {
            p[c]=z;
            p[32+c]=z;
        }
        p[0]=z+(j%2?-8:8);
        p[32]=z+(j>=96?8:0);
        for(int c=0;c<64;c++)
            p[64+c]=z+c-32+h*4+(j>=96?40:0);
    }
    // Include packing, both heads, synchronization and requantization.
    FLUSH_DATA_CACHE();
    uint32_t start=cycles();
    for(int step=0;step<layer.steps();step++) layer.run(step);
    yolo_attention_cycles=cycles()-start;

    FLUSH_DATA_CACHE();
    // The integer kernel uses the same rounded exponential weights
    // in both sums. Exercise all 100 keys in both heads.
    int extra[2];
    for(int i=0;i<2;i++) {
        int small=(int)roundf(32767.f*expf(-64.f*0.25f/sqrtf(32.f)));
        int base=i ? 32767 : small;
        int tail=i ? small : 32767;
        extra[i]=(int)roundf(40.f*(4*tail)/(96*base+4*tail));
    }
    for(int q=0;q<100;q++) for(int h=0;h<2;h++) {
        for(int c=0;c<64;c++) {
            int j=q*128+h*64+c;
            int expected=c-32+h*4+extra[q%2]+3;
            int actual=outputPSA[j];
            if(actual!=expected)
                test_fail(10000000+j,expected,actual);
        }
    }
    // An equal-score row makes D = 3,276,700. This also exercises
    // the signed low halves of the eight partial denominators. With
    // every V channel at a signed endpoint, both clip limits are used.
    for(int j=0;j<100;j++) {
        int8_t *p=inputPSA+256*j;
        for(int c=0;c<32;c++) p[c]=z;
        for(int c=0;c<64;c++) p[64+c]=(c&1)?127:-128;
    }
    FLUSH_DATA_CACHE();
    const GraphNodeYolo::Psa edge={10,z,3,GraphNodeYolo::Psa::factors(z,0.5f,0.25f),
                              inputPSA,outputPSA,scratch,clamp};
    edge.run(0);
    FLUSH_DATA_CACHE();
    for(int i=0;i<20;i++) for(int c=0;c<64;c++) {
        const int expect=(c&1)?127:-128;
        if(outputPSA[i*128+c]!=expect)
            test_fail(13000000+i*128+c,expect,outputPSA[i*128+c]);
    }
    unsigned long ticks=yolo_attention_cycles;
    char msg[96];
    snprintf(msg,sizeof(msg),"PSA 10x10 2 heads  %lu cycles  %lu us at 125 MHz\r\n",
             ticks,(ticks+62)/125);
    for(const char *p=msg;*p;p++) {
        while(!UartWriteAvailable()) {}
        UartWrite(*p);
    }
}

// Give each output channel one nonzero coefficient. Its expected value
// follows directly from the input coordinates, independently of tiling.
// Verify both full and short row bands against the scalar convolution. The last
// partial tile must leave its guard region intact.
static void testSquare(int ci,int stride,int out=8,int band=4,int co=64) {
    constexpr int zero=-57, pixels=10*10;
    alignas(4096) static int8_t x[pixels*128], w[9*128*64], y[pixels*64+64];
    alignas(4096) static int16_t clip[257];
    alignas(4096) static float scale[64], bias[64];
    const int h=out*stride;
    cnnClipTable(clip);
    memset(w,0,9*ci*co);
    memset(y,0x55,sizeof(y));
    for(int j=0;j<h*h*ci;j++) x[j]=(j*23+j/31)%103-51;
    for(int c=0;c<co;c++) {
        int tap=c%9, channel=(7*c+5)%ci;
        // Index the even/odd bytes of the same output lane independently.
        w[((c/8*9+tap)*ci/2+channel/2)*16+2*(c%8)+(channel&1)]=(c&2)?-1:1;
        scale[c]=1+(c&1);
        bias[c]=c%7-3;
    }
    const CnnConv p={h,ci,co,3,stride,0,zero,w,scale,bias,clip};
    for(int first=0;first<out;first+=band) {
        const int end=first+band<=out?first+band:out;
        FLUSH_DATA_CACHE();
        kernel_cnn_conv(ztaGetNextJobId(0),&p,x,y,first,end);
        while(!ztaIsJobQueueDone(0)) {}
        FLUSH_DATA_CACHE();
        // The next band and the guard must survive each submission.
        for(unsigned j=0;j<sizeof(y);j++) {
            int expected=0x55;
            if(j<unsigned(end*out*co)) {
                int c=j%co, tap=c%9;
                int r=(j/co/out)*stride+tap/3-1;
                int col=(j/co%out)*stride+tap%3-1;
                int value=(r<0 || col<0 || r>=h || col>=h)
                    ?zero:x[(r*h+col)*ci+(7*c+5)%ci];
                expected=((c&2)?-value:value)*(1+(c&1))+c%7-3;
            }
            if(y[j]!=expected) test_fail(13000000+ci*10000+first*1000+j,expected,y[j]);
        }
    }
}

// An independent sparse oracle for the pointwise pipeline. The first
// six pixels need a drain without a second tile. Continue on an unaligned
// pixel boundary, cover an 80-channel tail and check the untouched suffix.
// Sweep input counts across the resident bank capacity. A stale streamed slot is
// invisible in tests that fit entirely in one bank.
static void testPoint(int ci,int co) {
    constexpr int side=6, pixels=side*side;
    alignas(4096) static int8_t x[pixels*512], w[512*80], y[pixels*80+64];
    alignas(4096) static int16_t clip[257];
    alignas(4096) static float scale[80], bias[80];
    cnnClipTable(clip);
    memset(w,0,ci*co);
    memset(y,0x55,sizeof(y));
    for(int i=0;i<pixels*ci;i++) x[i]=(i*23+i/13)%55-27;
    for(int c=0;c<co;c++) {
        // Vary the positive tap across blocks. Always subtract a late tap.
        int last=ci-1-c%16;
        if(ci==16) {
            // The unpacked fallback can have coincident taps.
            w[(c/8*ci)*8+c%8]=1;
            w[(c/8*ci+last)*8+c%8]-=1;
        } else {
            // Pair adjacent inputs within each output lane.
            int lane=c/8*ci*8+2*(c%8);
            int tap=ci>=128 ? 64*(c%(ci/64)) : 0;
            w[lane+16*(tap/2)]=1;
            w[lane+16*(last/2)+(last&1)]=-1;
        }
        scale[c]=1+(c&1);
        bias[c]=c%7-3;
    }
    const CnnConv p={side,ci,co,1,1,0,-9,w,scale,bias,clip};
    for(int first=0;first<side;) {
        int end=first?side:1;
        FLUSH_DATA_CACHE();
        kernel_cnn_conv(ztaGetNextJobId(0),&p,x,y,first,end);
        while(!ztaIsJobQueueDone(0)) {}
        FLUSH_DATA_CACHE();
        for(unsigned i=0;i<sizeof(y);i++) {
            int expected=0x55;
            if(i<unsigned(end*side*co)) {
                int c=i%co;
                const int8_t *v=x+i/co*ci;
                int tap=ci>=128 ? 64*(c%(ci/64)) : 0;
                expected=(v[tap]-v[ci-1-c%16])*(1+(c&1))+c%7-3;
            }
            if(y[i]!=expected) test_fail(20000000+ci*10000+i,expected,y[i]);
        }
        first=end;
    }
}

// Opposite corners of each filter exercise the halo and input zero point.
// Check the untouched rows after each split, including partial 4x4 tiles.
// Compare packed channel pairs and spatial pairs against the same signed reference on
// stride and channel tails.
static void testDepth(int k,int stride,int co,int out=10) {
    const int h=out*stride;
    alignas(4096) static int8_t x[20*20*80], w[49*80], y[20*20*80+64];
    alignas(4096) static float scale[80], bias[80];
    alignas(4096) static int16_t clip[257];
    cnnClipTable(clip);
    memset(y,0x55,sizeof(y));
    memset(w,0,co*k*k);
    for(int i=0;i<h*h*co;++i) x[i]=(i*23+i/13)%55-27;
    for(int c=0;c<co;++c) {
        int lane=c/8*k*k*8+c%8;
        w[lane]=1;
        w[lane+(k*k-1)*8]=-1;
        scale[c]=1+(c&1);
        bias[c]=c%7-3;
    }
    const CnnConv p={h,co,co,k,stride,1,-9,w,scale,bias,clip};
    for(int first=0;first<out;) {
        int end=first?out:6;
        FLUSH_DATA_CACHE();
        kernel_cnn_conv(ztaGetNextJobId(0),&p,x,y,first,end);
        while(!ztaIsJobQueueDone(0)) {}
        FLUSH_DATA_CACHE();
        for(unsigned i=0;i<unsigned(out*out*co+64);++i) {
            int expected=0x55;
            if(i<unsigned(end*out*co)) {
                int c=i%co, row=i/co/out*stride, col=i/co%out*stride, r=k/2;
                int lhs=(row<r || col<r)?p.zero:x[((row-r)*h+col-r)*co+c];
                int rhs=(row+r>=h || col+r>=h)?p.zero:x[((row+r)*h+col+r)*co+c];
                expected=(lhs-rhs)*(1+(c&1))+c%7-3;
            }
            if(y[i]!=expected) test_fail(30000000+k*1000000+stride*100000+i,expected,y[i]);
        }
        first=end;
    }
}

alignas(4096) static int8_t output[MaxBytes+64];
void testCnnMove();
// Run packed and unpacked paths in one process. Repeated program switches expose
// dependencies on registers left by a previous kernel.
void run_cnn() {
    testCnnMove();
    for (unsigned i=0; i<sizeof(cases)/sizeof(cases[0]); ++i) {
        const Case &v=cases[i];
        for (unsigned j=0;j<sizeof(output);++j) output[j]=0x55;
        // Exercise both a complete launch and the row continuation used
        // by the camera graph. Check the untouched tail after each case.
        int step = (i % 2) ? 1 : v.rows;
        for (int row=0; row<v.rows; row+=step) {
            FLUSH_DATA_CACHE();
            kernel_cnn_conv(ztaGetNextJobId(0), &v.p, v.input, output, row, row+step);
            while (!ztaIsJobQueueDone(0)) {}
            FLUSH_DATA_CACHE();
        }
        for (unsigned j=0; j<sizeof(output); ++j) {
            int expected = j<v.count ? v.golden[j] : 0x55;
            if (output[j]!=expected) test_fail(i*1000000+j,expected,output[j]);
        }
    }
    testPoint(16,32);  // Plain fallback outside the packed 3x3 path.
    testPoint(32,32);
    testPoint(48,32);
    testPoint(64,64);  // Separate 32-channel groups, one per hart.
    testPoint(64,80);  // Shared filters, including the last 16 channels.
    testPoint(80,80);
    testPoint(96,64);
    testPoint(128,32);
    testPoint(128,80);  // Multiple resident blocks and a 16-channel tail.
    testPoint(160,32);  // Generic 32-channel streaming path.
    testPoint(192,32);
    testPoint(256,32);  // All four blocks resident.
    testPoint(384,32);  // Three resident blocks, one streaming slot.
    testPoint(512,32);
    testDepth(3,1,80);
    testDepth(3,2,32);
    testDepth(7,1,32);
    testDepth(3,2,64);     // B0/B1, stride two, split through a 4x4 tile.
    testDepth(3,1,64,20);  // B0/B1, stride one, full 128-bit stores.
    testSquare(32,2);
    testSquare(64,1);
    testSquare(128,1);
    // Two clipped square bands followed by a horizontal two-row drain.
    testSquare(64,1,10);
    // Pair vertically with the two-row tail, then verify all four cores
    // on a resident 16-channel filter and the streamed 48-channel fallback.
    testSquare(64,1,10,8);
    testSquare(64,1,10,9);  // 15 valid paired threads and a one-row drain.
    testSquare(16,1,16,16,16); // Two pairs of cores, two sums per thread.
    testSquare(48,1,8,8,32);
    testConvert();
    testAttention();
}
