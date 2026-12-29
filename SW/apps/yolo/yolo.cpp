// SPDX-License-Identifier: Apache-2.0
#include "yolo.h"
#include "attention.h"
#include "kernels/yolo.h"
#include "kernels/route.h"
#include "../../base/zuf.h"
#include "../../hal/hal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>

namespace {
// Little-endian file ABI shared with models/yolo_format.py. All offsets are bytes.
enum Kind { Conv=1, Slice, Concat, Add, Pool, Upsample, Attention, Value };
constexpr unsigned ModelOps=131;
// Host-side view of a few scalar ZUF keys. This is never cast onto file bytes.
// Tensor offsets are relative to the mutable activation arena. The four
// Conv offsets below are relative to graph.parameters, which stays read-only.
struct Config {
    uint32_t bytes, size, tensors, ops, workspace, heads[6];
};
struct Tensor {
    uint32_t size, channels, offset;
    int32_t zero;
    float scale;
    // The activation arena stores one signed byte per NHWC element. Validate
    // dimensions before evaluating this product.
    unsigned bytes() const { return size * size * channels; }
};
struct Op {
    uint32_t kind, out, in[4], k, stride, depthwise, arg;
    uint32_t weight, scale, bias, spu;
};
static_assert(sizeof(Tensor)==20 && sizeof(Op)==56, "YOLOv10n ZUF schema 3");

#ifdef ZTA_SIM
// Match signed SPU saturation on the PC, including -128.
int8_t clip(int v) { return (int8_t)std::max(-128,std::min(127,v)); }
// Round once after adding the two Q15 contributions to match PCORE.
int8_t quant(int v,const Tensor &t) { return clip(((v+16384)>>15)+t.zero); }
#endif
// Convert a scale ratio to fixed point outside the element loop.
int factor(float ratio) { return (int)roundf(ratio*32768.f); }
// Gen1 320 board total for class scan + box decode, 2184 us.
// Limit normalized box edges to the source image.
float unit(float v) { return std::max(0.f,std::min(1.f,v)); }
// Align workspace views inside the overallocated block. Retain the original pointer
// for free().
uint8_t *alignedPage(void *base) {
    return (uint8_t *)(((uintptr_t)base+4095)&~(uintptr_t)4095);
}

} // namespace

struct GraphNodeYolo::Model {
    // ZUF views point into the embedded file on Gen1 or a single external
    // buffer. Keep them valid while the graph can submit commands.
    ZUF file;
    void *work=nullptr;
    const uint8_t *data=nullptr;
    Config config={};
    const Tensor *t=nullptr;
    const Op *ops=nullptr;
    int8_t *arena=nullptr;
    void *attentionWork=nullptr;
    int16_t *clamp=nullptr;
    float distance[3][256]; // exp(-difference * scale) for each box head
#ifndef ZTA_SIM
    const int16_t *stream[ModelOps][4]={};
    // An operation needs either add coefficients or attention scales.
    union Params { YoloAdd add; YoloAttention::Factors attention; };
    Params *coeff=nullptr;
    int16_t *pack=nullptr;

    // Count on the first pass, initialize once on the second. The header
    // is one short before an aligned SPU transfer. Keep each DMA in one page.
    // The sizing pass uses a null base. The second pass builds the same offsets once.
    // Identity routes need no coefficient table.
    unsigned routes(uint8_t *base) {
        unsigned n=0;
        if(base) {
            pack=(int16_t *)(base+14);
            clamp=pack+264;
            yoloPackTable(pack);
            yoloClipTable(clamp);
            coeff=(Params *)(base+1088);
            static_assert(1088+ModelOps*sizeof(Params)<=4096,"coefficients fit");
        }
        for(unsigned i=0;i<config.ops;i++) {
            const Op &o=ops[i];
            if(o.kind==Conv) continue;
            if(o.kind==Attention) {
                const Tensor &a=t[o.in[0]];
                if(base) coeff[i].attention=YoloAttention::factors(a.zero,a.scale,t[o.out].scale);
                continue;
            }
            const Tensor &out=t[o.out];
            if(o.kind==Add) {
                const Tensor &a=t[o.in[0]], &b=t[o.in[1]];
                if(base) coeff[i].add=yoloAdd(a.zero,b.zero,factor(a.scale/out.scale),
                                          factor(b.scale/out.scale),out.zero);
                continue;
            }
            for(unsigned j=0;j<4 && o.in[j]!=UINT32_MAX;j++) {
                const Tensor &a=t[o.in[j]];
                int m=factor(a.scale/out.scale);
                if(m==32768 && a.zero==out.zero) continue;
                if(base) {
                    int16_t *lut=(int16_t *)(base+4096*(1+n/3)+1040*(n%3)+14);
                    yoloRouteTable(lut,m,a.zero,out.zero);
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
    void submit(uint32_t job,unsigned i) {
        const Op &o=ops[i];
        const Tensor &a=t[o.in[0]], &b=t[o.out];
        const int8_t *x=ptr(o.in[0]);
        int8_t *y=ptr(o.out);
        if(o.kind==Add) {
            kernel_yolo_add(job,&coeff[i].add,clamp,b.bytes(),x,ptr(o.in[1]),y);
        } else if(o.kind==Pool) {
            kernel_yolo_pool(job,b.size,x,(int8_t *)attentionWork,y,stream[i][0]);
        } else if(o.kind==Upsample) {
            YoloRoute r={x,(int)a.channels,0,(int)b.channels,stream[i][0]};
            kernel_yolo_up(job,&r,a.size,a.size,y);
        } else {
            YoloRoute r[4];
            int n=0;
            if(o.kind==Slice) {
                r[n++]={x,(int)a.channels,(int)(o.arg*b.channels),(int)b.channels,stream[i][0]};
            } else if(o.kind==Value) {
                // Two [Q32,K32,V64] heads per pixel.
                for(int h=0;h<2;h++)
                    r[n++]={x,256,128*h+64,64,stream[i][0]};
            } else {
                for(unsigned j=0;j<4 && o.in[j]!=UINT32_MAX;j++) {
                    int width=t[o.in[j]].channels;
                    r[n++]={ptr(o.in[j]),width,0,width,stream[i][j]};
                }
            }
            kernel_yolo_move(job,r,n,b.size*b.size,b.channels,y);
        }
    }
#endif
#ifdef ZTA_YOLO_PROFILE
    static_assert(YoloProfile::NumOps==ModelOps,"profile storage must match the model");
    YoloProfile profile;
#endif

    ~Model() { free(work); }
    // Resolve the offline lifetime plan. A later value may reuse the bytes of a dead
    // tensor, so never cache a view beyond its last use.
    int8_t *ptr(unsigned id) const { return arena+t[id].offset; }

    // Setup is outside the frame timer. Require the family and component before
    // interpreting any records. Bind validated directory entries directly to the
    // page-aligned ZUF image.
    bool load(const char *filename) {
        // Resolve named records once, outside Execute(). Hot-path operand
        // selection is an integer offset addition, never a string search.
        if(file.Open(filename,"YOLOv10","detection",8*1024*1024)!=ZtaStatusOk)
            return false;
        Config &h=config;
        uint32_t schema,nHeads,nTensorBytes,nOpBytes;
        char *variant;
        uint32_t *heads;
        uint8_t *tensors,*operations,*parameters;
        if(!file.ReadItemU32("yolo.schema",schema) || schema!=3 ||
           !file.ReadItemString("yolo.variant",&variant) || strcmp(variant,"n") ||
           !file.ReadItemU32("yolo.input_size",h.size) ||
           (h.size!=256 && h.size!=320 && h.size!=640) ||
           !file.ReadItemU32("graph.workspace",h.workspace) ||
           !h.workspace || h.workspace>16*1024*1024 ||
           !file.ReadArrayU32("yolo.heads",nHeads,&heads) || nHeads!=6 ||
           !file.ReadArrayU8("graph.tensors",nTensorBytes,&tensors) ||
           nTensorBytes!=(ModelOps+1)*sizeof(Tensor) ||
           !file.ReadArrayU8("graph.operations",nOpBytes,&operations) ||
           nOpBytes!=ModelOps*sizeof(Op) ||
           !file.ReadArrayU8("graph.parameters",h.bytes,&parameters) ||
           ((uintptr_t)parameters & 4095)) {
            printf("Expected YOLOv10n schema 3 with a page-aligned parameter block.\r\n");
            return false;
        }
        h.tensors=ModelOps+1;
        h.ops=ModelOps;
        memcpy(h.heads,heads,sizeof(h.heads));
        t=(const Tensor *)tensors;
        ops=(const Op *)operations;
        data=parameters;
        if(!validate()) {
            printf("Invalid YOLOv10n tensor, parameter range or operation.\r\n");
            return false;
        }
        unsigned grid=h.size/32;
        unsigned offset=(h.workspace+4095u)&~4095u;
        // SPPF intermediate and head maxima reuse the attention buffer.
        // The largest class map has 4*grid rows and columns, 80 classes
        // and one maximum per 8 bytes. SPPF needs grid*grid*128 bytes.
        unsigned peakBytes=4*grid*4*grid*80/8;
        unsigned end=offset+std::max(peakBytes,YoloAttention::bytes(grid));
        unsigned bytes=end;
#ifndef ZTA_SIM
        end=(end+4095u)&~4095u;
        bytes=end+routes(nullptr);
#endif
        work=malloc(4095+bytes);
        if(!work) return false;
        arena=(int8_t *)alignedPage(work);
        attentionWork=arena+offset;
#ifndef ZTA_SIM
        routes((uint8_t *)arena+end);
#endif
        for(int i=0;i<3;i++) for(int j=0;j<256;j++)
            distance[i][j]=std::exp(-j*t[h.heads[2*i]].scale);
        FLUSH_DATA_CACHE();
        return true;
    }

    // Check references, sizes and packing before issuing DMA. The descriptor tables
    // are immutable for the lifetime of this graph.
    bool validate() const {
        const Config &h=config;
        if(h.workspace%64 || t[0].size!=h.size || t[0].channels!=3 || t[0].zero!=-128)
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
        for(unsigned i=0;i<h.ops;i++) {
            const Op &o=ops[i];
            if(o.out!=i+1 || o.in[0]>i) return false;
            const Tensor &a=t[o.in[0]], &b=t[o.out];
            unsigned nin=0, channels=0;
            for(auto id:o.in) {
                if(id==UINT32_MAX) break;
                if(id>i || t[id].size!=a.size || t[id].scale/b.scale>100.f) return false;
                ++nin;
                channels+=t[id].channels;
            }
            if(o.kind==Conv) {
                if((o.k!=1 && o.k!=3 && o.k!=7) || (o.stride!=1 && o.stride!=2) ||
                   b.size*o.stride!=a.size || b.channels%8 ||
                   (o.depthwise && a.channels!=b.channels)) return false;
                unsigned pitch=o.depthwise?1:((a.channels+15)&~15u);
                if(o.weight%512 || o.scale%128 || o.bias%128 || o.spu%1024 ||
                   !region(o.weight,b.channels*o.k*o.k*pitch) ||
                   !region(o.bias,b.channels*4) || !region(o.scale,b.channels*4) ||
                   !region(o.spu,514) || *(const int16_t *)(data+o.spu)!=1) return false;
            } else if(o.kind==Upsample) {
                if(b.size!=a.size*2 || b.channels!=a.channels || b.channels%8) return false;
            } else if(a.size!=b.size) return false;
            else if(o.kind==Slice) {
                if(o.arg>1 || a.channels!=2*b.channels || b.channels%8) return false;
            } else if(o.kind==Concat) {
                if(channels!=b.channels) return false;
                for(unsigned j=0;j<nin;j++) if(t[o.in[j]].channels%8) return false;
            } else if(o.kind==Add) {
                if(nin!=2 || a.channels!=b.channels || channels!=2*b.channels || b.bytes()%128)
                    return false;
                // The SPU clips after the combined Q15 result. Its input is signed 12-bit.
                if((a.scale+t[o.in[1]].scale)/b.scale>7.f) return false;
            } else if(o.kind==Pool) {
                if(a.channels!=128 || b.channels!=128 || a.size!=h.size/32) return false;
            } else if(o.kind==Attention || o.kind==Value) {
                if(a.size!=h.size/32 || a.channels!=256 || b.channels!=128) return false;
            } else return false;
        }
        for(int i=0;i<6;i++) {
            if(h.heads[i]>=h.tensors) return false;
            const Tensor &a=t[h.heads[i]];
            if(a.size!=h.size/(8u<<(i/2)) || a.channels!=(i%2?80u:64u)) return false;
        }
        return true;
    }

#ifdef ZTA_SIM
    // Independent scalar reference for the PC simulator.
    // This PC path is an independent check for the accelerated routes. Preserve
    // whole-expression rounding and output channel order.
    void cpu(const Op &o,unsigned first,unsigned end) {
        const Tensor &a=t[o.in[0]], &b=t[o.out];
        const int8_t *x=ptr(o.in[0]);
        int8_t *y=ptr(o.out);
        const int n=b.size, c=b.channels, begin=first*n, stop=end*n;
        int m=factor(a.scale/b.scale);
        if(o.kind==Add) {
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
                    int j=o.kind==Value ? 128*(k/64)+64+k%64 :
                          o.kind==Slice ? o.arg*c+k : k;
                    y[i*c+k]=quant((p[j]-a.zero)*m,b);
                }
            }
        }
    }
#endif
};

// Release the workspace and the backing ZUF together after graph use.
GraphNodeYolo::~GraphNodeYolo() { delete model; }
// The resize node must use the resolution exported in the model.
int GraphNodeYolo::Size() const { return model ? model->config.size : 0; }

// Load once. Publish the model only after all metadata and workspace checks succeed.
// No weights are loaded inside Execute.
ZtaStatus GraphNodeYolo::Create(TENSOR *input,const char *file) {
    if(!input || !file || model) return ZtaStatusFail;
    Model *m=new Model;
    if(!m || !m->load(file)) {
        delete m;
        printf("Cannot load YOLOv10n model %s\r\n",file);
        return ZtaStatusFail;
    }
    model=m;
    image=input;
    return ZtaStatusOk;
}

// Run after the upstream resize node has created its output tensor. A mismatched
// shape would change every subsequent memory stride.
ZtaStatus GraphNodeYolo::Verify() {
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
// Never advance into a reused arena slot before completion.
ZtaStatus GraphNodeYolo::Execute(int queue,int stepMode) {
    if(!model) return ZtaStatusFail;
    Model &m=*model;
    if(!AllRequestAreCompleted(queue)) return ZtaStatusPending;
#ifdef ZTA_YOLO_PROFILE
    auto &timing=m.profile;
    timing.mark(YoloProfile::Other);
#endif
    FLUSH_DATA_CACHE();
    if(!op && !row) {
        // Consume one complete resized frame before returning to the camera.
        const uint8_t *src=(const uint8_t *)image->GetBuf();
        const int area=Size()*Size();
        int8_t *input=m.ptr(0);
#ifdef ZTA_SIM
        for(int i=0;i<area;i++) for(int c=0;c<3;c++) input[3*i+c]=src[c*area+i]-128;
#else
        kernel_yolo_pack(GetJobId(queue),src,input,area,m.pack);
        while(!AllRequestAreCompleted(queue)) {}
#endif
#ifdef ZTA_YOLO_PROFILE
        timing.mark(YoloProfile::Pack);
#endif
    }
    if(op==m.config.ops) {
        decode(queue);
#ifdef ZTA_YOLO_PROFILE
        timing.mark(YoloProfile::Decode);
#endif
        op=row=0;
        return ZtaStatusOk;
    }
    const Op &o=m.ops[op];
    const Tensor &a=m.t[o.in[0]], &b=m.t[o.out];
    if(o.kind==Attention) {
#ifdef ZTA_SIM
        auto factors=YoloAttention::factors(a.zero,a.scale,b.scale);
#else
        auto factors=m.coeff[op].attention;
#endif
        YoloAttention layer={(int)b.size,a.zero,b.zero,factors,
                             m.ptr(o.in[0]),m.ptr(o.out),m.attentionWork,m.clamp};
        layer.run(row);
#ifdef ZTA_YOLO_PROFILE
        timing.mark(op); // This attention call includes its completion wait.
#endif
        if(++row==unsigned(layer.steps())) { row=0; ++op; }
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
        } else if(yoloUse4x4(b.size,a.channels,b.channels,o.k,o.depthwise)) {
            unsigned band=b.size%8 ? 8u : 4u;
            rows=std::max(band,rows&~(band-1));
        } else if(!o.depthwise && o.k==3 && a.channels>=16 && b.size%16==0) {
            rows=(rows+1u)&~1u;
        }
        // One pointwise submission per layer on the 320 detector. Keep
        // the work limit and tile-aligned bands for larger resolutions.
        if(yoloUsePointwise(a.channels,o.k,o.stride,o.depthwise)) {
            rows=std::max(1u,6000000u/cost);
            unsigned pixels=NUM_PCORE==4 && b.channels%32==16 ? 32u : 16u;
            unsigned band=1;
            while((band*b.size)%pixels) band*=2;
            rows=(m.config.size==320 || b.size<=10) ? b.size : ((rows+band-1)/band)*band;
        }
        // A 320 input fits each depthwise layer in one short submission.
        // Bound the larger resolutions at a whole number of tile rows.
        if(yoloUseDepthwise(o.k,o.stride,o.depthwise)) rows=40;
        end=std::min(end,row+rows);
    }
#endif
    if(o.kind==Conv) {
        YoloConv p={(int)a.size,(int)a.channels,(int)b.channels,(int)o.k,(int)o.stride,
                    (int)o.depthwise,a.zero,(const int8_t *)(m.data+o.weight),
                    (const float *)(m.data+o.scale),(const float *)(m.data+o.bias),
                    (const int16_t *)(m.data+o.spu)};
#ifdef ZTA_SIM
        ref_yolo_conv(&p,m.ptr(o.in[0]),m.ptr(o.out),row,end);
#else
        FLUSH_DATA_CACHE();
        kernel_yolo_conv(GetJobId(queue),&p,m.ptr(o.in[0]),m.ptr(o.out),row,end);
#endif
    } else {
#ifdef ZTA_SIM
        m.cpu(o,row,end);
#else
        m.submit(GetJobId(queue),op);
#endif
    }
#ifdef ZTA_YOLO_PROFILE
    timing.complete(op,queue);
#endif
    row=end;
    if(row==b.size) { row=0; ++op; }
    return ZtaStatusPending;
}

// One-to-one head. Select the four highest box/class pairs above 0.25.
// Each box side is the expectation of a softmax over 16 distance bins.
// Gen1 320 board total for class scan + box decode, 2184 us.
// The one-to-one export needs no NMS. Filter low logits with the PCORE maxima, then
// compute four 16-bin expectations only for winners. Lookup tables remove repeated
// exponentials.
void GraphNodeYolo::decode(int queue) {
    const Model &m=*model;
    struct Pick { int head, pixel, label; float logit; };
    Pick best[MaxResults];
    count=0;
    for(int h=0;h<6;h+=2) {
        const int id=m.config.heads[h+1];
        const Tensor &cls=m.t[id];
        const int8_t *scores=m.ptr(id);
        int threshold=(int)std::floor(-1.09861229f/cls.scale)+cls.zero;
#ifndef ZTA_SIM
        int8_t *maxima=(int8_t *)m.attentionWork;
        kernel_yolo_max(GetJobId(queue),scores,maxima,cls.bytes());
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
                float p=m.distance[pick.head/2][peak-dist[j]];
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
// The caller attaches camera preprocessing to the same frame counters.
YoloProfile &GraphNodeYolo::Profile() { return model->profile; }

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
