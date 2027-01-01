// SPDX-License-Identifier: Apache-2.0
#include "cnn.h"
#include "kernels/route.h"
#include "kernels/cnn.h"
#include "../../hal/hal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace cnn;

namespace {
#ifdef ZTA_SIM
// Match signed SPU saturation on the PC, including -128.
int8_t clip(int v) { return (int8_t)std::max(-128,std::min(127,v)); }
// Round once after adding the two Q15 contributions to match PCORE.
int8_t quant(int v,const Tensor &t) { return clip(((v+16384)>>15)+t.zero); }
#endif
// Convert a scale ratio to fixed point outside the element loop.
int factor(float ratio) { return (int)roundf(ratio*32768.f); }
// Align workspace views inside the overallocated block. Retain the original pointer
// for free().
uint8_t *alignedPage(void *base) {
    return (uint8_t *)(((uintptr_t)base+4095)&~(uintptr_t)4095);
}

} // namespace

Model::~Model() { free(work); }

#ifndef ZTA_SIM
// Count on the first pass, initialize once on the second. The header
// is one short before an aligned SPU transfer. Keep each DMA in one page.
// The sizing pass uses a null base. The second pass builds the same offsets once.
// Identity routes need no coefficient table.
unsigned Model::routes(uint8_t *base) {
    unsigned n=0;
    if(base) {
        pack=(int16_t *)(base+14);
        clamp=pack+264;
        cnnPackTable(pack);
        cnnClipTable(clamp);
        coeff=(CnnAdd *)(base+1088);
    }
    for(unsigned i=0;i<config.ops;i++) {
        const Op &o=ops[i];
        if(o.kind==Conv || channelOp(o.kind)) continue;
        const Tensor &out=t[o.out];
        if(o.kind==Add) {
            const Tensor &a=t[o.in[0]], &b=t[o.in[1]];
            if(base) coeff[i]=cnnAdd(a.zero,b.zero,factor(a.scale/out.scale),
                                      factor(b.scale/out.scale),out.zero);
            continue;
        }
        for(unsigned j=0;j<4 && o.in[j]!=UINT32_MAX;j++) {
            const Tensor &a=t[o.in[j]];
            int m=factor(a.scale/out.scale);
            if(m==32768 && a.zero==out.zero) continue;
            if(base) {
                int16_t *lut=(int16_t *)(base+4096*(1+n/3)+1040*(n%3)+14);
                cnnRouteTable(lut,m,a.zero,out.zero);
                stream[i][j]=lut;
            }
            ++n;
        }
    }
    return (1+(n+2)/3)*4096;
}

// Gen1 320 board total for 14 concat 5191 us, 18 split 2181 us, value 64 us.
// Describe the source offsets and spans instead of copying bytes on RISC-V. Add,
// pool and upsample have dedicated schedules with separate profile totals.
void Model::submit(uint32_t job,unsigned i) {
    const Op &o=ops[i];
    const Tensor &a=t[o.in[0]], &b=t[o.out];
    const int8_t *x=ptr(o.in[0]);
    int8_t *y=ptr(o.out);
    if(channelOp(o.kind)) {
        kernel_cnn_channel(job,&channel[channelId[i]],x,
                           o.kind==Gate?ptr(o.in[1]):nullptr,y,clamp);
    } else if(o.kind==Add) {
        kernel_cnn_add(job,&coeff[i],clamp,b.bytes(),x,ptr(o.in[1]),y);
    } else if(o.kind==Pool) {
        kernel_cnn_pool(job,b.size,x,(int8_t *)scratch,y,stream[i][0]);
    } else if(o.kind==Upsample) {
        CnnRoute r={x,(int)a.channels,0,(int)b.channels,stream[i][0]};
        kernel_cnn_up(job,&r,a.size,a.size,y);
    } else {
        CnnRoute r[4];
        int n=0;
        if(o.kind==Slice) {
            r[n++]={x,(int)a.channels,(int)(o.arg*b.channels),(int)b.channels,stream[i][0]};
        } else {
            for(unsigned j=0;j<4 && o.in[j]!=UINT32_MAX;j++) {
                int width=t[o.in[j]].channels;
                r[n++]={ptr(o.in[j]),width,0,width,stream[i][j]};
            }
        }
        kernel_cnn_move(job,r,n,b.size*b.size,b.channels,y);
    }
}
#endif

// Bind graph tables in place. Sizes come from the typed ZUF records so a
// different graph does not require recompiling the scheduler. Bound every
// count before computing an index or allocating memory on a 32-bit target.
bool Model::bind() {
    Config &h=config;
    uint32_t nt,no;
    uint8_t *tensors,*operations,*parameters;
    if(!h.size || h.size>640 || h.size%16 ||
       !file.ReadItemU32("graph.workspace",h.workspace) ||
       !h.workspace || h.workspace>16*1024*1024 || h.workspace%64 ||
       !file.ReadArrayU8("graph.tensors",nt,&tensors) ||
       !file.ReadArrayU8("graph.operations",no,&operations) ||
       !no || no%sizeof(Op) || no>MaxOps*sizeof(Op) ||
       !file.ReadArrayU8("graph.parameters",h.bytes,&parameters) ||
       ((uintptr_t)parameters & 4095)) return false;
    h.ops=no/sizeof(Op);
    h.tensors=h.ops+1;
    if(nt!=h.tensors*sizeof(Tensor) || !h.outputs || h.outputs>h.ops) return false;
    t=(const Tensor *)tensors;
    ops=(const Op *)operations;
    data=parameters;
    return validate();
}

// Keep the ONNX lifetime plan, scratch, persistent adapter state and SPU
// tables in one allocation. The original ZUF remains the only weight copy.
bool Model::allocate() {
    const unsigned offset=(config.workspace+4095u)&~4095u;
    const unsigned persistent=offset+((scratchBytes+63u)&~63u);
    const unsigned channels=(persistent+stateBytes+3)&~3u;
    unsigned count=0;
    for(unsigned i=0;i<config.ops;i++) if(channelOp(ops[i].kind)) ++count;
    unsigned bytes=channels+count*sizeof(CnnChannel);
#ifndef ZTA_SIM
    const unsigned tables=(bytes+4095u)&~4095u;
    bytes=tables+routes(nullptr);
#endif
    work=malloc(4095+bytes);
    if(!work) return false;
    arena=(int8_t *)alignedPage(work);
    scratch=arena+offset;
    state=arena+persistent;
    channel=(CnnChannel *)(arena+channels);
    count=0;
    for(unsigned i=0;i<config.ops;i++) {
        const Op &o=ops[i];
        if(!channelOp(o.kind)) continue;
        const Tensor &a=t[o.in[0]], &b=t[o.out];
        const Tensor *g=o.kind==Gate ? &t[o.in[1]] : nullptr;
        int pixels=a.size*a.size;
        channelId[i]=count;
        channel[count++]={pixels,(int)a.channels,a.zero,g?g->zero:0,b.zero,
                          (2.f*a.scale/b.scale)*(g?g->scale:1.f/pixels)};
    }
#ifndef ZTA_SIM
    routes((uint8_t *)arena+tables);
#endif
    FLUSH_DATA_CACHE();
    return true;
}

// Check references, sizes and packing before issuing DMA. The descriptor tables
// are immutable for the lifetime of this graph.
bool Model::validate() {
    const Config &h=config;
    // The reserved prefix of a schema 2 parameter record contains one
    // count and three 256-word SPU tables. Schema 1 still packs RGB-128.
    if(extended && (h.bytes<2048 || *(const int16_t *)data!=3)) return false;
    if(t[0].size!=h.size || t[0].channels!=3 || (!extended && t[0].zero!=-128))
        return false;
    for(unsigned i=0;i<h.tensors;i++) {
        const Tensor &a=t[i];
        if(!a.size || a.size>h.size || !a.channels || a.channels>1024 ||
           a.zero < -128 || a.zero > 127 || !(a.scale>=1.e-9f && a.scale<100.f) ||
           a.offset%64 || a.offset>h.workspace || a.bytes()>h.workspace-a.offset)
            return false;
    }
    auto region=[&](unsigned pos,unsigned bytes) {
        // The parameter record has its own origin. Check the start before
        // subtracting it so a corrupt offset cannot wrap the end check.
        return pos<=h.bytes && bytes<=h.bytes-pos;
    };
    // last[t] is the final writer step during which t must still be
    // readable. Output tensors stay live through the model's decoder.
    static_assert(MaxOps+1<=255,"last use index width");
    uint8_t last[MaxOps+1]={};
    bool grouped=false;
    for(unsigned i=0;i<h.ops;i++) {
        const Op &o=ops[i];
        if(o.out!=i+1 || o.in[0]>i) return false;
        const Tensor &a=t[o.in[0]], &b=t[o.out];
        unsigned nin=0, channels=0;
        // Inputs must precede the result and occupy consecutive slots.
        for(unsigned j=0;j<4;j++) {
            uint32_t id=o.in[j];
            if(id==UINT32_MAX) continue;
            if(j!=nin || id>i) return false;
            if(t[id].size!=(o.kind==Gate && j==1 ? 1u : a.size)) return false;
            // A ReLU can be zero on the entire calibration set. Its tiny
            // range makes sx/sy huge. Conv uses precomputed FP32 factors,
            // never the Q15 route coefficients that need this bound.
            if(!(extended && o.kind==Conv) && t[id].scale/b.scale>100.f) return false;
            last[id]=i+1;
            ++nin;
            channels+=t[id].channels;
        }
        if(!o.kind || (o.kind!=Add && o.kind!=Concat && o.kind!=Gate && nin!=1)) return false;
        if(o.kind==Conv) {
            if(o.depthwise>1 || o.arg>(extended?4u:1u) || (o.stride!=1 && o.stride!=2) ||
               b.size*o.stride!=a.size || b.channels%8 ||
               (o.depthwise && (a.channels!=b.channels ||
                                !cnnUseDepthwise(o.k,o.stride,true)))) return false;
            // Dense 3x3 weights are paired unconditionally by the exporter.
            // Reject shapes for which the dispatcher would choose plain bytes.
            if(!o.depthwise) {
                if(o.k==3) {
                    if((b.channels!=16 && b.channels%32) ||
                       (a.channels%16 && !(a.channels==3 && o.stride==2))) return false;
                } else if(o.k!=1 || o.stride!=1 || a.channels%(extended?8:16)) return false;
            }
            unsigned pitch=o.depthwise?1:((a.channels+15)&~15u);
            if(o.weight%512 || o.scale%128 || o.bias%128 || o.spu%1024 ||
               !region(o.weight,b.channels*o.k*o.k*pitch) ||
               !region(o.bias,b.channels*4) || !region(o.scale,b.channels*4) ||
               !region(o.spu,514)) return false;
            int maps=*(const int16_t *)(data+o.spu);
            if(maps!=1) {
                // Only the following depthwise coefficients know all four
                // input scales. Reject any route or output that would use
                // the largest group's scale for the entire activation.
                if(!extended || i || maps!=4 || a.channels!=3 || b.channels!=16 ||
                   o.k!=3 || o.stride!=2 || o.depthwise || o.spu%4096 || !region(o.spu,2050) ||
                   h.ops<2 || ops[1].kind!=Conv || !ops[1].depthwise || ops[1].in[0]!=1)
                    return false;
                grouped=true;
            }
        } else if(channelOp(o.kind)) {
            if(!extended || a.channels!=b.channels || b.channels%8 ||
               a.scale/b.scale>32.f) return false;
            if(o.kind==Average) {
                if(b.size!=1) return false;
            } else {
                if(nin!=2 || a.size!=b.size || t[o.in[1]].channels!=a.channels ||
                   t[o.in[1]].zero!=-128 || t[o.in[1]].scale!=1.f/255.f) return false;
            }
        } else if(o.kind==Upsample) {
            if(b.size!=a.size*2 || b.channels!=a.channels || b.channels%8) return false;
        } else if(a.size!=b.size) return false;
        else if(o.kind==Slice) {
            if(o.arg>1 || a.channels!=2*b.channels || b.channels%8) return false;
        } else if(o.kind==Concat) {
            if(nin<2 || channels!=b.channels) return false;
            for(unsigned j=0;j<nin;j++) if(t[o.in[j]].channels%8) return false;
        } else if(o.kind==Add) {
            if(nin!=2 || a.channels!=b.channels || channels!=2*b.channels || b.bytes()%8)
                return false;
            // The SPU clips after the combined Q15 result. Its input is signed 12-bit.
            if((a.scale+t[o.in[1]].scale)/b.scale>7.f) return false;
        } else if(o.kind==Pool) {
            if(a.channels!=128 || b.channels!=128) return false;
            scratchBytes=std::max(scratchBytes,b.bytes());
        }
        // Model-specific opcodes have one same-size input. Configure()
        // checks their channel layout and rejects every unknown opcode.
    }
    for(unsigned i=0;i<h.outputs;i++) {
        unsigned id=h.heads[i];
        if(!id || id>=h.tensors || last[id]==h.tensors) return false;
        last[id]=h.tensors;
    }
    if(grouped && last[1]!=2) return false;
    // Earlier tensors can share memory only if their final read preceded
    // this write. This includes the current op's inputs, even for Add.
    for(unsigned i=1;i<h.tensors;i++) {
        for(unsigned j=0;j<i;j++) {
            if(last[j]>=i && t[i].offset<t[j].offset+t[j].bytes() &&
               t[j].offset<t[i].offset+t[i].bytes()) return false;
        }
    }
    return true;
}

#ifdef ZTA_SIM
// The PC simulator checks accelerated routes independently. Preserve
// whole-expression rounding and output channel order.
void Model::cpu(const Op &o,unsigned first,unsigned end) {
    const Tensor &a=t[o.in[0]], &b=t[o.out];
    const int8_t *x=ptr(o.in[0]);
    int8_t *y=ptr(o.out);
    const int n=b.size, c=b.channels, begin=first*n, stop=end*n;
    int m=factor(a.scale/b.scale);
    if(channelOp(o.kind)) {
        const CnnChannel &p=channel[channelId[o.out-1]];
        // Independent row-major scalar oracle. Center before summing, so
        // border padding contributes zero and the gate can reach 255.
        for(unsigned i=0;i<b.bytes();i++) {
            int sum=0;
            if(o.kind==Average) {
                for(int j=0;j<p.pixels;j++) sum+=int(x[j*c+i])-p.zero;
            } else sum=(x[i]-p.zero)*(ptr(o.in[1])[i%c]-p.otherZero);
            int v=(int)(sum*p.twice);
            y[i]=clip((v+(v<0?-1:1))/2+p.outZero);
        }
    } else if(o.kind==Add) {
        const Tensor &other=t[o.in[1]];
        const int8_t *z=ptr(o.in[1]);
        int k=factor(other.scale/b.scale);
        for(int i=begin*c;i<stop*c;i++)
            y[i]=quant((x[i]-a.zero)*m+(z[i]-other.zero)*k,b);
    } else if(o.kind==Pool) {
        for(int i=begin;i<stop;i++) {
            int8_t *v=y+i*c;
            memset(v,0x80,c);
            for(int r=std::max(0,i/n-2);r<=std::min(n-1,i/n+2);r++)
                for(int j=std::max(0,i%n-2);j<=std::min(n-1,i%n+2);j++) {
                    const int8_t *p=x+(r*n+j)*c;
                    for(int k=0;k<c;k++) v[k]=std::max(v[k],p[k]);
                }
            for(int k=0;k<c;k++) v[k]=quant((v[k]-a.zero)*m,b);
        }
    } else if(o.kind==Concat) {
        unsigned offset=0;
        for(auto id:o.in) {
            if(id==UINT32_MAX) break;
            const Tensor &src=t[id];
            int mul=factor(src.scale/b.scale);
            for(int i=begin;i<stop;i++) {
                const int8_t *p=ptr(id)+i*src.channels;
                int8_t *q=y+i*c+offset;
                for(unsigned k=0;k<src.channels;k++) q[k]=quant((p[k]-src.zero)*mul,b);
            }
            offset+=src.channels;
        }
    } else {
        for(int i=begin;i<stop;i++) {
            int pixel=o.kind==Upsample?(i/n/2)*(n/2)+(i%n/2):i;
            const int8_t *p=x+pixel*a.channels;
            for(int k=0;k<c;k++) {
                int j=o.kind==Slice ? o.arg*c+k : k;
                y[i*c+k]=quant((p[j]-a.zero)*m,b);
            }
        }
    }
}
#endif

// Release the workspace and the backing ZUF together after graph use.
GraphNodeCNN::~GraphNodeCNN() { delete model; }
// The resize node must use the resolution exported in the model.
int GraphNodeCNN::Size() const { return model ? model->config.size : 0; }

// The identity strings are checked by ZUF before interpreting the graph.
bool GraphNodeCNN::ReadMetadata(Model &m) {
    uint32_t version;
    if(!m.file.ReadItemU32("cnn.schema",version) || (version!=1 && version!=2)) return false;
    m.extended=version==2;
    return m.file.ReadItemU32("cnn.input_size",m.config.size) &&
           m.file.ReadArrayU32("cnn.outputs",m.config.outputs,&m.config.heads);
}

// The shared executor implements only the built-in operators. A decoder
// can opt into additional opcodes by validating them during setup.
bool GraphNodeCNN::Configure(Model &m) {
    for(unsigned i=0;i<m.config.ops;++i)
        if(custom(m.ops[i].kind)) return false;
    return true;
}
ZtaStatus GraphNodeCNN::RunCustom(int,unsigned,unsigned) { return ZtaStatusFail; }

// Publish a model only after validation. A failed load remains retryable.
ZtaStatus GraphNodeCNN::Load(TENSOR *input,const char *id,const char *name,
                             const char *component,uint32_t maxBytes) {
    if(!input || !id || model) return ZtaStatusFail;
    Model *m=new Model;
    if(!m || m->file.Open(id,name,component,maxBytes)!=ZtaStatusOk ||
       !ReadMetadata(*m) || !m->bind() || !Configure(*m) || !m->allocate()) {
        delete m;
        printf("Cannot load %s/%s CNN model %s\r\n",name,component,id);
        return ZtaStatusFail;
    }
    model=m;
    image=input;
    return ZtaStatusOk;
}

// Run after the upstream resize node has created its output tensor. A mismatched
// shape would change every subsequent memory stride.
ZtaStatus GraphNodeCNN::Verify() {
    if(!model || image->GetFormat()!=TensorFormatSplit ||
       image->GetDataType()!=TensorDataTypeUint8 || image->GetObjType()!=TensorObjTypeRGB ||
       image->GetDimension()->size()!=3 || image->GetDimension(0)!=3 ||
       image->GetDimension(1)!=Size() || image->GetDimension(2)!=Size())
        return ZtaStatusFail;
    return ZtaStatusOk;
}

// Gen1 320 board total for full camera detection, 306947 us.
// This is the frame total including camera and display. A single Execute call issues
// bounded work. Returning Pending lets the camera graph run while hardware drains.
// A hardware fence protects reused arena slots even when RV32 starts
// preparing the next layer before the previous store has completed.
ZtaStatus GraphNodeCNN::Execute(int queue,int stepMode) {
    if(!model) return ZtaStatusFail;
    Model &m=*model;
    // The DP cannot bypass an indication. Every built-in submission ends
    // in ztaJobDone(), whose CALLBACK uses DP_CONDITION_ALL_FLUSH. This
    // orders both VMs, the FPU and all stores before another job issues.
    // Let RV32 build the next descriptors while that fence is pending.
    // Draining in software at every boundary left the entire accelerator
    // idle for thousands of cycles before even submitting the next job.
    //
    // Keep the input handoff, CPU decode and custom-node handoffs strict.
    // Schema 2 uses accelerator-only intermediate tensors. Never skip
    // cache maintenance for a tensor crossing the CPU boundary. The outer
    // Graph::run still polls the response queue at every bounded step.
    const bool stream=m.extended && op<m.config.ops && !custom(m.ops[op].kind)
                      && (!op || !custom(m.ops[op-1].kind));
    const bool internal=stream && (op || row);
    if(!internal && !AllRequestAreCompleted(queue)) return ZtaStatusPending;
#ifdef ZTA_CNN_PROFILE
    auto &timing=m.profile;
    timing.mark(CnnProfile::Other);
#endif
    if(!internal) FLUSH_DATA_CACHE();
    if(!op && !row) {
        // Consume one complete resized frame before returning to the camera.
        const uint8_t *src=(const uint8_t *)image->GetBuf();
        const int area=Size()*Size();
        int8_t *input=m.ptr(0);
#ifdef ZTA_SIM
        for(int c=0;c<3;c++) for(int i=0;i<area;i++) {
            int u=src[c*area+i];
            if(m.extended) {
                // Input is unsigned. Use the positive 0..255 portion of
                // the same three SPU maps as the planar hardware load.
                const int16_t *s=(const int16_t *)m.data+1+256*c+2*(u>>5);
                input[3*i+c]=s[1]+((s[0]*(u&31)+16)>>5);
            } else input[3*i+c]=u-128;
        }
#else
        if(m.extended) kernel_cnn_rgb(GetJobId(queue),src,input,area,(const int16_t *)m.data);
        else kernel_cnn_pack(GetJobId(queue),src,input,area,m.pack);
        bool drainPack=!stream;
#ifdef ZTA_CNN_PROFILE
        drainPack=drainPack || timing.active;
#endif
        if(drainPack) while(!AllRequestAreCompleted(queue)) {}
#endif
#ifdef ZTA_CNN_PROFILE
        timing.mark(CnnProfile::Pack);
#endif
    }
    if(op==m.config.ops) {
        Decode(queue);
#ifdef ZTA_CNN_PROFILE
        timing.mark(CnnProfile::Decode);
#endif
        op=row=0;
        return ZtaStatusOk;
    }
    const Op &o=m.ops[op];
    const Tensor &a=m.t[o.in[0]], &b=m.t[o.out];
    if(custom(o.kind)) {
        // An adapter owns its special operator's step granularity. Advance
        // only when the adapter has issued its final slice.
        ZtaStatus status=RunCustom(queue,op,row);
        if(status==ZtaStatusFail) return status;
#ifdef ZTA_CNN_PROFILE
        timing.complete(op,queue);
#endif
        if(status==ZtaStatusPending) ++row;
        else { row=0; ++op; }
        return ZtaStatusPending;
    }
    unsigned end=b.size;
    // Bound work per graph step so a camera frame or abort can be handled
    // between slices. Completion is checked before accessing shared buffers.
#ifndef ZTA_SIM
    if(stepMode>=0 && o.kind==Conv) {
        unsigned cost=b.size*b.channels*o.k*o.k*(o.depthwise?8:a.channels);
        unsigned rows=std::max(1u,2000000u/cost);
        // Amortize setup across whole tile bands on the 320 detector.
        // The heaviest 40x40 blocks yield to the display every 16 rows.
        // Width 10 uses three 3x10 tiles and one clipped row.
        if(!o.depthwise && o.k==3 && m.config.size==320) {
            rows=40;
            if(b.size==10) rows=9;
            else if(b.size==20) rows=16;
            else if(b.size==40 && b.channels==64) rows=a.channels==64 ? 16 : 20;
        } else if(cnnUse4x4(b.size,a.channels,b.channels,o.k,o.depthwise)) {
            unsigned band=b.size%8 ? 8u : 4u;
            rows=std::max(band,rows&~(band-1));
        } else if(!o.depthwise && o.k==3 && a.channels>=16 && b.size%16==0) {
            rows=(rows+1u)&~1u;
        }
        // One pointwise submission per layer on the 320 detector. Keep
        // the work limit and tile-aligned bands for larger resolutions.
        if((m.extended && !o.depthwise && o.k==1) ||
           cnnUsePointwise(a.channels,o.k,o.stride,o.depthwise)) {
            rows=std::max(1u,6000000u/cost);
            unsigned pixels=b.channels%(NUM_PCORE*8)==NUM_PCORE*4 ? 32u : 16u;
            unsigned band=1;
            while((band*b.size)%pixels) band*=2;
            rows=(m.config.size==320 || b.size<=10) ? b.size : ((rows+band-1)/band)*band;
        }
        // A 320 input fits each depthwise layer in one short submission.
        // Bound the larger resolutions at a whole number of tile rows.
        if(cnnUseDepthwise(o.k,o.stride,o.depthwise)) rows=40;
        end=std::min(end,row+rows);
    }
#endif
    if(o.kind==Conv) {
        CnnConv p={(int)a.size,(int)a.channels,(int)b.channels,(int)o.k,(int)o.stride,
                    (int)o.depthwise,a.zero,(const int8_t *)(m.data+o.weight),
                    (const float *)(m.data+o.scale),(const float *)(m.data+o.bias),
                    (const int16_t *)(m.data+o.spu),m.extended};
#ifdef ZTA_SIM
        ref_cnn_conv(&p,m.ptr(o.in[0]),m.ptr(o.out),row,end);
#else
        if(!stream) FLUSH_DATA_CACHE();
        kernel_cnn_conv(GetJobId(queue),&p,m.ptr(o.in[0]),m.ptr(o.out),row,end);
#endif
    } else {
#ifdef ZTA_SIM
        m.cpu(o,row,end);
#else
        m.submit(GetJobId(queue),op);
#endif
    }
#ifdef ZTA_CNN_PROFILE
    timing.complete(op,queue);
#endif
    row=end;
    if(row==b.size) { row=0; ++op; }
    return ZtaStatusPending;
}

#ifdef ZTA_CNN_PROFILE
CnnProfile &GraphNodeCNN::Profile() { return model->profile; }

static inline uint32_t profileTicks() {
#ifdef ZTA_VERILATOR
    return cnnRtlTicks();
#else
    return Time2Get();
#endif
}

// Start a fresh sample so idle time between frames cannot leak into the first
// slot.
void CnnProfile::begin() {
    memset(samples,0,sizeof(samples));
    active=true;
    last=profileTicks();
}

// Use an unsigned delta between adjacent marks. A frame may exceed the
// 32-bit counter period (2^32 / MAIN_CLOCK_HZ seconds). The totals use 64 bits.
// Attribute elapsed ticks to the completed interval, then restart from the same
// timestamp.
void CnnProfile::mark(unsigned slot) {
    if(!active) return;
    uint32_t now=profileTicks();
    samples[slot].ticks+=uint32_t(now-last);
    ++samples[slot].calls;
    last=now;
}

// Only the sampled detection drains each submitted slice. Otherwise
// work remains asynchronous, exactly as in the camera demo.
// Drain the profiled slice so time spent waiting for hardware is charged to its
// owner.
void CnnProfile::complete(unsigned slot,int queue) {
    if(!active) return;
    while(!ztaIsJobQueueDone(queue)) {}
    mark(slot);
}
// Close the measured window before generating any output.
void CnnProfile::end() {
    mark(Other);
    active=false;
}
#endif
