// SPDX-License-Identifier: Apache-2.0
#include "cnn.h"
#include "../../hal/hal.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

using namespace cnn;

#ifdef ZTA_CNN_PROFILE
namespace {
#ifdef ZTA_SIM
// SW/sim_pc/base/sim_pc.c scales the SDL counter to 120 MHz.
constexpr unsigned ticksPerUs=120;
const char targetName[]="PC";
#else
constexpr unsigned ticksPerUs=125; // Gen1 main_clock_c
// Keep previous Gen1 logs readable. The larger build has twice
// the MACs per clock, so distinguish it before computing utilization.
#if NUM_PCORE == 8
const char targetName[]="8-PCORE";
#else
const char targetName[]="Gen1";
#endif
#endif

// Keep formatting and slow HAL UART writes outside the measurement interval.
__attribute__((format(printf,1,2)))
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

enum Group { ColorOp,ResizeOp,PackOp,Conv1,Conv3,Conv7,DW1,DW3,DW5,DW7,VectorOp,MeanOp,GateOp,
             SplitOp,ConcatOp,AddOp,PoolOp,UpsampleOp,AttentionOp,ValueOp,
             DecodeOp,CameraOp,OtherOp,Groups };
const char *const names[]={
    "Color","Resize","Pack","Conv1x1","Conv3x3","Conv7x7","DW1x1","DW3x3","DW5x5","DW7x7",
    "Vector","GlobalAvg","Gate",
    "Split","Concat","Add","MaxPool5","Upsample","Attention","Value",
    "Decode","Camera","Other"
};
static_assert(sizeof(names)/sizeof(*names)==Groups,"profile labels");

// Keep dense and depthwise totals separate. Their MAC counts and filter sharing
// differ.
Group group(const Model &m,const Op &o) {
    switch(o.kind) {
        case Conv:
            if(o.depthwise) return o.k==3?DW3:o.k==1?DW1:o.k==5?DW5:DW7;
            if(m.extended && o.k==1 && m.t[o.out].size==1) return VectorOp;
            return o.k==3?Conv3:o.k==1?Conv1:Conv7;
        case Slice: return SplitOp;
        case Concat: return ConcatOp;
        case Add: return AddOp;
        case Pool: return PoolOp;
        case Upsample: return UpsampleOp;
        case Average: return MeanOp;
        case Gate: return GateOp;
        // Reserved by the original detector. Only the adapter executes them.
        case 7: return AttentionOp;
        case 8: return ValueOp;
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
void GraphNodeCNN::PrintProfile(unsigned frame,unsigned width,unsigned height,
                                 uint32_t screenMs,uint32_t previousMs,
                                 unsigned crop,int boxes) const {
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
    add(ColorOp,CnnProfile::Color);
    add(ResizeOp,CnnProfile::Resize);
    add(PackOp,CnnProfile::Pack);
    for(unsigned i=0;i<m.config.ops;i++) add(group(m,m.ops[i]),i);
    add(DecodeOp,CnnProfile::Decode);
    add(CameraOp,CnnProfile::Camera);
    add(OtherOp,CnnProfile::Other);

    const char *title=boxes>=0?"YOLO":"CNN";
    uartLine("\r\n%s PROFILE BEGIN  %s  %u MHz  %dx%d  frame %u",
             title,targetName,ticksPerUs,Size(),Size(),frame);
    if(boxes>=0) uartLine("  boxes %d",boxes);
    uartLine("\r\n");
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
    const unsigned w=crop?crop:width,h=crop?crop:height;
    snprintf(shape,sizeof(shape),"%ux%ux3 -> %ux%ux3",width,height,w,h);
    row("-",ColorOp,shape,CnnProfile::Color);
    if(crop && !s[CnnProfile::Color].calls)
        snprintf(shape,sizeof(shape),"%ux%ux3 crop %u -> %dx%dx3",width,height,crop,Size(),Size());
    else
        snprintf(shape,sizeof(shape),"%ux%ux3 -> %dx%dx3",w,h,Size(),Size());
    row("-",ResizeOp,shape,CnnProfile::Resize);
    snprintf(shape,sizeof(shape),"%dx%dx3 RGB -> signed INT8",Size(),Size());
    row("-",PackOp,shape,CnnProfile::Pack);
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
        if(o.kind==Gate)
            snprintf(shape,sizeof(shape),"%ux%ux%u * 1x1x%u",(unsigned)a.size,(unsigned)a.size,
                     (unsigned)a.channels,(unsigned)a.channels);
        row(index,group(m,o),shape,i,o.kind==Conv?o.stride:0);
    }
    row("-",DecodeOp,boxes>=0?"6 heads -> boxes":"logits -> top five",CnnProfile::Decode);
    row("-",CameraOp,"Camera + display during inference",CnnProfile::Camera);
    row("-",OtherOp,"Graph, polling and gaps",CnnProfile::Other);
    uartLine("%s PROFILE END  Press p for another sample\r\n",title);
}
#endif
