// SPDX-License-Identifier: Apache-2.0
// Full tensor extents for the 320 detector and the 224 classifier.
// This dimension sweep needs no TFTP, learned weights or CPU convolution.
// The small fixtures in test.cpp check individual taps, permutations,
// rounding and continuation. Here we check every byte at production
// dimensions, including the output tail, with a closed-form reference.
// The separate model replays apply the real coefficients and activations.
#include "tests/test.h"
#include "../kernels/cnn.h"
#include "../kernels/route.h"
#include <cstring>

namespace {
enum Kind : uint16_t { Conv, Depth, Split, Join, Add, Pool, Up, Attention, Value, Mean, Gate };
struct Shape {
    Kind kind;
    uint16_t side, out, co, inputs[4];
    uint16_t k=0, stride=1, maps=1;  // k is the branch number for Split.
};
#include "shapes.inc"

// Only the standalone test needs these buffers. Initialize explicitly so
// neither the load image nor the startup clear grows by more than one MiB.
// The largest filter is 1024 x 1000 and the largest output 160 x 160 x 16.
// The filter and the input are read-only and use identical unit samples.
constexpr int Capacity=160*160*16, Guard=64;
alignas(4096) int8_t ones[1024*1000] __attribute__((section(".noinit")));
alignas(4096) int8_t result[Capacity+Guard] __attribute__((section(".noinit")));
alignas(4096) int8_t pool[10*10*128];
alignas(4096) int16_t maps[1025], clip[257];
alignas(4096) float scale[1024], bias[1024];
alignas(16) CnnAdd add;

void waitForStore() {
    while(!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
}

// For a dense filter every real input and every pad byte equals one.
// Each output sees k*k*ci products. Depthwise uses just its own channel.
// Remove this exact sum in the bias. The four signed results repeat
// across every vector. This catches a bad count in a padded 8-channel
// tail and a lost core at the 1000-wide head. The signed fixtures in
// test.cpp exercise negative sums and the upper accumulator half.
void convolve(const Shape &s,bool extended) {
    int ci=s.inputs[0], k=s.k, co=s.co;
    bool dw=s.kind==Depth;
    int sum=k*k*(dw?1:ci);
    for(int c=0;c<co;c++) bias[c]=float((c&3)-2-sum);
    const CnnConv p={s.side,ci,co,k,s.stride,dw,1,ones,scale,bias,
                     s.maps==4?maps:clip,extended};
    // Match the bounded dense 3x3 bands used by both demo graphs.
    // In particular width 10 alternates a 15-thread path and a drain.
    int rows=s.out;
    if(k==3 && !dw) {
        if(extended) {
            rows=2000000/(s.out*co*9*ci);
            if(!rows) rows=1;
        } else if(s.out==10) rows=9;
        else if(s.out==20) rows=16;
        else if(s.out==40 && co==64) rows=ci==64?16:20;
        else rows=40;
    } else if(dw) rows=40;
    FLUSH_DATA_CACHE();
    for(int first=0;first<s.out;first+=rows) {
        int end=first+rows<s.out?first+rows:s.out;
        kernel_cnn_conv(ztaGetNextJobId(0),&p,ones,result,first,end);
        waitForStore();
    }
}

// With constant one inputs, an equal-weight residual average, a mean,
// and a unit gate all return one. Movement tests in move.cpp separately
// distinguish data order, signed rescaling, offsets and clipping.
void transform(const Shape &s) {
    int side=s.side, pixels=side*side, ci=s.inputs[0], co=s.co;
    CnnRoute route[4];
    CnnChannel channel={pixels,ci,0,0,0,s.kind==Mean?2.f/pixels:2.f};
    FLUSH_DATA_CACHE();
    uint32_t job=ztaGetNextJobId(0);
    switch(s.kind) {
    case Add:
        kernel_cnn_add(job,&add,clip,pixels*ci,ones,ones,result);
        break;
    case Gate:
    case Mean:
        kernel_cnn_channel(job,&channel,ones,s.kind==Gate?ones:nullptr,result,clip);
        break;
    case Pool:
        kernel_cnn_pool(job,side,ones,pool,result,nullptr);
        break;
    case Up:
        route[0]={ones,ci,0,ci,nullptr};
        kernel_cnn_up(job,route,side,side,result);
        break;
    case Split:
        route[0]={ones,ci,s.k*co,co,nullptr};
        kernel_cnn_move(job,route,1,pixels,co,result);
        break;
    case Join: {
        int n=0;
        for(int width:s.inputs) if(width) route[n++]={ones,width,0,width,nullptr};
        kernel_cnn_move(job,route,n,pixels,co,result);
        break;
    }
    case Value:
        route[0]={ones,256,64,64,nullptr};
        route[1]={ones,256,192,64,nullptr};
        kernel_cnn_move(job,route,2,pixels,co,result);
        break;
    default: TEST_FAIL();
    }
    waitForStore();
}

// Expected words repeat over the tensor. The sparse and random tests
// elsewhere in the suite check order inside and between these words.
void checkResult(int id,int bytes,const int8_t *expected) {
    // Compare one word at a time with a register. A second reference
    // array with the same page alignment thrashes the Gen1 data cache.
    // Recover the precise byte on a mismatch or a short final word.
    uint32_t word;
    memcpy(&word,expected,4);
    int pos=0;
    for(;pos+4<=bytes;pos+=4) {
        uint32_t actual;
        memcpy(&actual,result+pos,4);
        if(actual!=word) break;
    }
    for(;pos<bytes;pos++) if(result[pos]!=expected[pos&3])
        test_fail(id*1000000+pos,expected[pos&3],result[pos]);
    for(int i=bytes;i<bytes+Guard;i++) if(result[i]!=0x55)
        test_fail(id*1000000+i,0x55,result[i]);
}

// Input packing and decoder scans sit outside the exported operator
// list. Keep their full dimensions here as well. These buffers already
// contain unit samples, so a pack subtracting 128 returns -127 and a
// maximum over eight samples returns one. The smaller channel and move
// fixtures separately vary the RGB planes and reduction lanes.
void endpoints() {
    const int8_t packed[4]={-127,-127,-127,-127};
    const uint8_t *src=(const uint8_t *)ones;
    cnnPackTable(maps);
    const int detector=Detector[0].side*Detector[0].side;
    memset(result,0x55,3*detector+Guard);
    FLUSH_DATA_CACHE();
    kernel_cnn_pack(ztaGetNextJobId(0),src,result,detector,maps);
    waitForStore();
    checkResult(50,3*detector,packed);

    const int classifier=Classifier[0].side*Classifier[0].side;
    maps[0]=3;
    for(int i=1;i<3;i++) memcpy(maps+1+i*256,maps+1,512);
    memset(result,0x55,3*classifier+Guard);
    FLUSH_DATA_CACHE();
    kernel_cnn_rgb(ztaGetNextJobId(0),src,result,classifier,maps);
    waitForStore();
    checkResult(51,3*classifier,packed);

    // The 80 class scores at 40, 20 and 10 pixels per side reduce
    // to eight lane maxima per group of 64 scores, including the tail.
    int id=52;
    for(int side=40;side>=10;side/=2) {
        int scores=80*side*side;
        memset(result,0x55,scores/8+Guard);
        FLUSH_DATA_CACHE();
        kernel_cnn_yolo_max(ztaGetNextJobId(0),ones,result,scores);
        waitForStore();
        checkResult(id++,scores/8,ones);
    }
}

void run(const Shape &s, bool extended, int id) {
    if(s.kind==Attention) {
        // testAttention() already checks this full grid and both heads.
        if(s.side!=10 || s.inputs[0]!=256 || s.co!=128 || s.out!=10) TEST_FAIL();
        return;
    }
    int bytes=s.out*s.out*s.co;
    if(bytes>Capacity || s.co>1024) TEST_FAIL();
    memset(result,0x55,bytes+Guard);
    bool conv=s.kind==Conv || s.kind==Depth;
    if(conv) convolve(s,extended);
    else transform(s);
    // The generated table uses base 60+i for YOLO or 160+i for MobileNet.
    const int8_t group[4]={-2,-1,0,1};
    checkResult(id,bytes,conv?group:ones);
}
}

void testCnnShapes() {
    memset(ones,1,sizeof(ones));
    endpoints();
    for(float &x:scale) x=1;
    cnnClipTable(clip);
    maps[0]=4;
    for(int m=0;m<4;m++) memcpy(maps+1+256*m,clip+1,512);
    add=cnnAdd(0,0,16384,16384,0);
    int id=60;
    for(const Shape &s:Detector) run(s,false,id++);
    id=160;
    for(const Shape &s:Classifier) run(s,true,id++);
}
