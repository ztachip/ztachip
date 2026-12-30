// SPDX-License-Identifier: Apache-2.0
#include "yolo.h"
#include "kernels/route.h"
#include "../llm/kernels/llm_m.h"
#include "../../base/util.h"
#include "../../hal/hal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <new>

using namespace cnn;

namespace {
// Private opcodes of this model adapter. The common scheduler does not
// need to know the Q/K/V layout or the number of COCO classes.
enum { Attention=7, Value=8 };
struct Decoder {
    GraphNodeYolo::Psa::Factors factors;
    float distance[3][256];
};

// Gen1 320 board total for class scan + box decode, 2184 us.
// Limit normalized box edges to the source image.
float unit(float v) { return std::max(0.f,std::min(1.f,v)); }
}

// Keep the shipped schema 3 image usable. New ONNX conversions use the
// shared CNN keys. Never accept a different model, component or variant.
bool GraphNodeYolo::ReadMetadata(Model &m) {
    char *variant;
    if(!m.file.ReadItemString("yolo.variant",&variant) || strcmp(variant,"n")) return false;
    uint32_t version;
    if(m.file.ReadItemU32("yolo.schema",version)) {
        return version==3 && m.file.ReadItemU32("yolo.input_size",m.config.size) &&
               m.file.ReadArrayU32("yolo.heads",m.config.outputs,&m.config.heads);
    }
    return GraphNodeCNN::ReadMetadata(m);
}

// Validate the six live heads and the two PSA operations before DMA. Reuse
// one workspace for SPPF, attention keys and the final class reduction.
// Only the decoder's exponential table must persist between frames.
bool GraphNodeYolo::Configure(Model &m) {
    const Config &h=m.config;
    if(h.ops!=131 || h.outputs!=6 || (h.size!=256 && h.size!=320 && h.size!=640))
        return false;
    for(unsigned i=0;i<h.outputs;i++) {
        const Tensor &a=m.t[h.heads[i]];
        if(a.size!=h.size/(8u<<(i/2)) || a.channels!=(i%2?80u:64u)) return false;
    }
    unsigned psa=0, value=0;
    for(unsigned i=0;i<h.ops;i++) {
        const Op &o=m.ops[i];
        if(o.kind<=Upsample) continue;
        if(o.kind==Attention) ++psa;
        else if(o.kind==Value) ++value;
        else return false;
        const Tensor &a=m.t[o.in[0]];
        if(a.size!=h.size/32 || a.channels!=256 || m.t[o.out].channels!=128) return false;
    }
    m.scratchBytes=std::max(m.scratchBytes,Psa::bytes(h.size/32));
    m.scratchBytes=std::max(m.scratchBytes,m.t[h.heads[1]].bytes()/8);
    m.stateBytes=sizeof(Decoder);
    return psa==1 && value==1;
}

ZtaStatus GraphNodeYolo::Create(TENSOR *input,const char *id) {
    if(Load(input,id,"YOLOv10","detection",8*1024*1024)!=ZtaStatusOk)
        return ZtaStatusFail;
    const Model &m=*model;
    auto *d=new (m.state) Decoder;
    for(unsigned i=0;i<m.config.ops;i++) {
        const Op &o=m.ops[i];
        if(o.kind!=Attention) continue;
        const Tensor &a=m.t[o.in[0]];
        d->factors=Psa::factors(a.zero,a.scale,m.t[o.out].scale);
    }
    for(int i=0;i<3;i++) for(int j=0;j<256;j++)
        d->distance[i][j]=std::exp(-j*m.t[m.config.heads[2*i]].scale);
    return ZtaStatusOk;
}

// Gen1 320 PSA total 3415 us, V extraction 64 us. Leave the two sets of
// [Q32,K32,V64] interleaved for attention. Only the positional branch
// needs contiguous V bytes, which the generic route kernel gathers.
ZtaStatus GraphNodeYolo::RunCustom(int queue,unsigned i,unsigned step) {
    Model &m=*model;
    const Op &o=m.ops[i];
    const Tensor &a=m.t[o.in[0]], &b=m.t[o.out];
    const int8_t *x=m.ptr(o.in[0]);
    int8_t *y=m.ptr(o.out);
    if(o.kind==Attention) {
        const auto &d=*static_cast<const Decoder *>(m.state);
        Psa layer={(int)b.size,a.zero,b.zero,d.factors,x,y,m.scratch,m.clamp};
        layer.run(step);
        return step+1==unsigned(layer.steps()) ? ZtaStatusOk : ZtaStatusPending;
    }
    if(o.kind!=Value) return ZtaStatusFail;
#ifdef ZTA_SIM
    int scale=(int)roundf((a.scale/b.scale)*32768.f);
    for(unsigned p=0;p<b.size*b.size;p++) for(int k=0;k<128;k++)
        y[128*p+k]=cnnCode(x[256*p+128*(k/64)+64+k%64],scale,a.zero,b.zero);
#else
    CnnRoute r[]={{x,256,64,64,m.stream[i][0]}, {x,256,192,64,m.stream[i][0]}};
    kernel_cnn_move(GetJobId(queue),r,2,b.size*b.size,b.channels,y);
#endif
    return ZtaStatusOk;
}

// YOLOv10n partial self-attention. Precompute the QK scale and output
// rescaling once when loading the graph. Both execution paths use them.
GraphNodeYolo::Psa::Factors GraphNodeYolo::Psa::factors(int zx,float sx,float sy) {
    return {sx*sx*0.1767766953f,2.f*(sx/sy),-float(zx)};
}

#ifdef ZTA_SIM
// Independent reference for the 320 detector. Use the same integer
// numerator and denominator, with the system exponential on the PC.
// PC reference. Sum the same rounded weights used for the numerator. Normalizing with
// unrounded probabilities changes the INT8 output.
static void referenceRowPair(const GraphNodeYolo::Psa &a,int head,int first) {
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
            int w=(int)(32767.0*std::exp(double(dot[j]-peak)*a.scales.score)+0.5);
            denom+=w;
            for(int c=0;c<64;c++) weighted[c]+=w*src[j*256+64+c];
        }
        for(int c=0;c<64;c++) {
            double value=(double(weighted[c])/denom-a.inputZero)*a.scales.twiceRatio*0.5;
            int v=(int)std::round(value)+a.outputZero;
            a.output[i*128+head*64+c]=(int8_t)(v>127?127:v< -128?-128:v);
        }
    }
}
#endif

// Gen1 320 board total for PSA layer 055, both heads / 10 calls, 3415 us.
// The earlier board BF16 path took 24280 us over 20 calls. On the 10x10 grid, use the
// two harts for adjacent rows and wait once after the pair so both can share the K
// page.
void GraphNodeYolo::Psa::run(int step) const {
    if(grid==10) {
        int head=step/5, first=20*(step%5);
#ifdef ZTA_SIM
        referenceRowPair(*this,head,first);
#else
        kernel_cnn_yolo_psa(input+head*128,first,inputZero,scales.score,scales.negativeZero,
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
        kernel_cnn_yolo_qkv(input,count,padded,head,inputZero,(uint16_t *)qkv);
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
    kernel_cnn_yolo_result((const uint16_t *)result,grid,ratio,outputZero,clip,
                       output+first*128+head*64);
    kernel_llm_done();
#endif
}

// One-to-one head. Select the four highest box/class pairs above 0.25.
// Each box side is the expectation of a softmax over 16 distance bins.
// Gen1 320 board total for class scan + box decode, 2184 us.
// The one-to-one export needs no NMS. Filter low logits with the PCORE maxima, then
// compute four 16-bin expectations only for winners. Lookup tables remove repeated
// exponentials.
void GraphNodeYolo::Decode(int queue) {
    const Model &m=*model;
    const auto &d=*static_cast<const Decoder *>(m.state);
    struct Pick { int head, pixel, label; float logit; };
    Pick best[MaxResults];
    count=0;
    for(int h=0;h<6;h+=2) {
        const int id=m.config.heads[h+1];
        const Tensor &cls=m.t[id];
        const int8_t *scores=m.ptr(id);
        int threshold=(int)std::floor(-1.09861229f/cls.scale)+cls.zero;
#ifndef ZTA_SIM
        int8_t *maxima=(int8_t *)m.scratch;
        kernel_cnn_yolo_max(GetJobId(queue),scores,maxima,cls.bytes());
        while(!AllRequestAreCompleted(queue)) {}
        FLUSH_DATA_CACHE();
#endif
        for(unsigned block=0;block<cls.bytes();block+=64) {
#ifndef ZTA_SIM
            // A block can cross pixel boundaries. Preserve the original
            // ordering for ties by examining surviving scores in order.
            const int8_t *p=maxima+block/8;
            if(*std::max_element(p,p+8)<=threshold) continue;
#endif
            for(unsigned i=block;i<block+64;i++) {
                if(scores[i]<=threshold) continue;
                float logit=(scores[i]-cls.zero)*cls.scale;
                int j=count;
                while(j>0 && best[j-1].logit<logit) {
                    if(j<MaxResults) best[j]=best[j-1];
                    --j;
                }
                if(j<MaxResults) {
                    best[j]={h,(int)(i/80),(int)(i%80),logit};
                    if(count<MaxResults) ++count;
                }
            }
        }
    }
    for(int i=0;i<count;i++) {
        const Pick &pick=best[i];
        const unsigned id=m.config.heads[pick.head];
        const Tensor &box=m.t[id];
        const int8_t *dist=m.ptr(id)+pick.pixel*64;
        float edge[4];
        for(int side=0;side<4;side++,dist+=16) {
            int peak=*std::max_element(dist,dist+16);
            float sum=0, weighted=0;
            for(int j=0;j<16;j++) {
                float p=d.distance[pick.head/2][peak-dist[j]];
                sum+=p;
                weighted+=p*j;
            }
            edge[side]=weighted/sum;
        }
        float cx=pick.pixel%box.size+.5f, cy=pick.pixel/box.size+.5f;
        results[i]={pick.label,1.f/(1.f+std::exp(-pick.logit)),
                    unit((cx-edge[0])/box.size),unit((cy-edge[1])/box.size),
                    unit((cx+edge[2])/box.size),unit((cy+edge[3])/box.size)};
    }
}

// Use the zero-based COCO order of the one-to-one head. The SSD background index does
// not apply.
const char *GraphNodeYolo::Label(int id) {
    static const char *const coco[]={
        "person","bicycle","car","motorcycle","airplane","bus","train","truck","boat","traffic light",
        "fire hydrant","stop sign","parking meter","bench","bird","cat","dog","horse","sheep","cow",
        "elephant","bear","zebra","giraffe","backpack","umbrella","handbag","tie","suitcase","frisbee",
        "skis","snowboard","sports ball","kite","baseball bat","baseball glove","skateboard","surfboard","tennis racket","bottle",
        "wine glass","cup","fork","knife","spoon","bowl","banana","apple","sandwich","orange",
        "broccoli","carrot","hot dog","pizza","donut","cake","chair","couch","potted plant","bed",
        "dining table","toilet","tv","laptop","mouse","remote","keyboard","cell phone","microwave","oven",
        "toaster","sink","refrigerator","book","clock","vase","scissors","teddy bear","hair drier","toothbrush"
    };
    return (unsigned)id<80 ? coco[id] : "?";
}

#ifdef ZTA_YOLO_PROFILE
namespace {
#ifdef ZTA_SIM
// SW/sim_pc/base/sim_pc.c scales the SDL counter to 120 MHz.
constexpr unsigned ticksPerUs=120;
const char targetName[]="PC";
#else
constexpr unsigned ticksPerUs=125; // Gen1 main_clock_c
const char targetName[]="Gen1";
#endif

// Write to the HAL directly. No formatting or UART access during sampling.
__attribute__((format(printf,1,2)))
// Keep formatting and slow UART writes outside the measurement interval.
void uartLine(const char *fmt,...) {
    char buf[176];
    va_list args;
    va_start(args,fmt);
    vsnprintf(buf,sizeof(buf),fmt,args);
    va_end(args);
    for(const char *p=buf;*p;++p) {
        while(!UartWriteAvailable()) {}
        UartWrite(*p);
    }
}

enum Group { ColorOp,ResizeOp,PackOp,Conv1,Conv3,Conv7,DW1,DW3,DW7,
             SplitOp,ConcatOp,AddOp,PoolOp,UpsampleOp,AttentionOp,ValueOp,
             DecodeOp,CameraOp,OtherOp,Groups };
const char *const names[]={
    "Color","Resize","Pack","Conv1x1","Conv3x3","Conv7x7","DW1x1","DW3x3","DW7x7",
    "Split","Concat","Add","MaxPool5","Upsample","Attention","Value",
    "Decode","Camera","Other"
};
static_assert(sizeof(names)/sizeof(*names)==Groups,"profile labels");

// Keep dense and depthwise totals separate. Their MAC counts and filter sharing
// differ.
Group group(const Op &o) {
    switch(o.kind) {
        case Conv:
            if(o.depthwise) return o.k==3?DW3:o.k==1?DW1:DW7;
            return o.k==3?Conv3:o.k==1?Conv1:Conv7;
        case Slice: return SplitOp;
        case Concat: return ConcatOp;
        case Add: return AddOp;
        case Pool: return PoolOp;
        case Upsample: return UpsampleOp;
        case Attention: return AttentionOp;
        case Value: return ValueOp;
        default: return OtherOp;
    }
}
// Use the profile clock for this build. Only Gen1 is timed at 125 MHz.
unsigned long us(uint64_t ticks) {
    return (unsigned long)((ticks+ticksPerUs/2)/ticksPerUs);
}
// Report tenths of a percent relative to the whole timed frame.
unsigned share(uint64_t ticks,uint64_t total) {
    return total ? (unsigned)((ticks*1000+total/2)/total) : 0;
}
} // namespace

// Print only after the final mark. Sum all calls to each operation before grouping to
// avoid counting sliced layers more than once.
void GraphNodeYolo::PrintProfile(unsigned frame,unsigned width,unsigned height,
                                 uint32_t screenMs,uint32_t previousMs) const {
    const Model &m=*model;
    const auto *s=m.profile.samples;
    struct Total { uint64_t ticks; unsigned layers,calls; };
    Total sums[Groups]={};
    uint64_t wall=0;
    auto add=[&](Group g,unsigned id) {
        if(!s[id].calls) return;
        sums[g].ticks+=s[id].ticks;
        sums[g].calls+=s[id].calls;
        sums[g].layers++;
        wall+=s[id].ticks;
    };
    add(ColorOp,YoloProfile::Color);
    add(ResizeOp,YoloProfile::Resize);
    add(PackOp,YoloProfile::Pack);
    for(unsigned i=0;i<m.config.ops;i++) add(group(m.ops[i]),i);
    add(DecodeOp,YoloProfile::Decode);
    add(CameraOp,YoloProfile::Camera);
    add(OtherOp,YoloProfile::Other);

    uartLine("\r\nYOLO PROFILE BEGIN  %s  %u MHz  %dx%d  frame %u  boxes %d\r\n",
             targetName,ticksPerUs,Size(),Size(),frame,Count());
    uartLine("Previous %lu ms  Profiled %lu ms  Total %lu us\r\n",
             (unsigned long)previousMs,(unsigned long)screenMs,us(wall));
    uartLine("SUMMARY       Ops  Calls     Total_us   Share\r\n");
    unsigned order[Groups];
    for(unsigned g=0;g<Groups;g++) order[g]=g;
    std::sort(order,order+Groups,[&](unsigned a,unsigned b) {
        return sums[a].ticks>sums[b].ticks;
    });
    for(unsigned g:order) {
        const Total &t=sums[g];
        if(!t.layers) continue;
        unsigned pct=share(t.ticks,wall);
        uartLine("%-12s %4u %6u %12lu %5u.%u%%\r\n",names[g],t.layers,t.calls,
                 us(t.ticks),pct/10,pct%10);
    }
    uartLine("DETAIL  %u model ops  Calls include all slices  Times in us\r\n",(unsigned)m.config.ops);
    uartLine(" ID  Operation  Input -> Output                  Stride Calls    Time_us\r\n");
    auto row=[&](const char *id,Group type,const char *shape,unsigned slot,unsigned stride=0) {
        if(!s[slot].calls) return;
        const char *st=stride==1?"1":stride==2?"2":"-";
        uartLine("%3s  %-10s %-36s %2s %5u %10lu\r\n",
                 id,names[type],shape,st,s[slot].calls,us(s[slot].ticks));
    };
    char shape[64];
    snprintf(shape,sizeof(shape),"%ux%ux3 -> %ux%ux3",width,height,width,height);
    row("-",ColorOp,shape,YoloProfile::Color);
    snprintf(shape,sizeof(shape),"%ux%ux3 -> %dx%dx3",width,height,Size(),Size());
    row("-",ResizeOp,shape,YoloProfile::Resize);
    snprintf(shape,sizeof(shape),"%dx%dx3 RGB -> signed INT8",Size(),Size());
    row("-",PackOp,shape,YoloProfile::Pack);
    for(unsigned i=0;i<m.config.ops;i++) {
        const Op &o=m.ops[i];
        const Tensor &a=m.t[o.in[0]], &b=m.t[o.out];
        char index[12],channels[24]={};
        snprintf(index,sizeof(index),"%03u",i);
        // Up to four inputs with the same spatial size. Show every branch.
        for(unsigned j=0;j<4 && o.in[j]!=UINT32_MAX;j++) {
            size_t n=strlen(channels);
            snprintf(channels+n,sizeof(channels)-n,"%s%u",j?"+":"",(unsigned)m.t[o.in[j]].channels);
        }
        snprintf(shape,sizeof(shape),"%ux%ux%s -> %ux%ux%u",
                 (unsigned)a.size,(unsigned)a.size,channels,(unsigned)b.size,(unsigned)b.size,(unsigned)b.channels);
        row(index,group(o),shape,i,o.kind==Conv?o.stride:0);
    }
    row("-",DecodeOp,"6 heads -> boxes",YoloProfile::Decode);
    row("-",CameraOp,"Camera + display during detection",YoloProfile::Camera);
    row("-",OtherOp,"Graph, polling and gaps",YoloProfile::Other);
    uartLine("YOLO PROFILE END  Press p for another sample\r\n");
}
#endif
