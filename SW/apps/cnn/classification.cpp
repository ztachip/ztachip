// SPDX-License-Identifier: Apache-2.0
#include "classification.h"
#include <cmath>
#include <cstring>
#include <new>

namespace {
constexpr unsigned Classes=1000;
struct Decoder {
    const char *label[Classes];
    float expMinus[256];
};
}

bool GraphNodeClassification::Configure(cnn::Model &m) {
    char *variant;
    uint32_t bytes;
    uint8_t *text;
    if(!GraphNodeCNN::Configure(m) || !m.extended ||
       !m.file.ReadItemString("mobilenet.variant",&variant) ||
       strcmp(variant,"small-1.0") || m.config.size!=224 || m.config.outputs!=1 ||
       !m.file.ReadArrayU8("classification.labels",bytes,&text)) return false;
    const auto &out=m.t[m.config.heads[0]];
    if(out.size!=1 || out.channels!=Classes) return false;
    // Validate the entire byte span before creating any persistent pointers.
    // Retaining one pointer per label avoids 1000 string scans per frame.
    const char *p=(const char *)text, *end=p+bytes;
    for(unsigned i=0;i<Classes;i++) {
        const char *next=(const char *)memchr(p,0,end-p);
        if(!next || next==p) return false;
        p=next+1;
    }
    if(p!=end) return false;
    labels=(const char *)text;
    m.stateBytes=sizeof(Decoder);
    return true;
}

ZtaStatus GraphNodeClassification::Create(TENSOR *input,const char *id) {
    if(Load(input,id,"MobileNetV3","classification",8*1024*1024)!=ZtaStatusOk)
        return ZtaStatusFail;
    auto *d=new (model->state) Decoder;
    const char *p=labels;
    for(auto &label:d->label) {
        label=p;
        p+=strlen(p)+1;
    }
    // With one affine logit quantizer, subtracting the largest score
    // cancels the zero point. The remaining differences span only 0..255.
    // Compute these exponentials once, outside the camera loop.
    float scale=model->t[model->config.heads[0]].scale;
    for(int i=0;i<256;i++) d->expMinus[i]=expf(-i*scale);
    return ZtaStatusOk;
}

// The ONNX output is the final Gemm's 1000 logits. All 79 lowered
// operators up to those bytes use the accelerator on Gen1. The demo
// adds ranking and probabilities here on RV32 after the queue drains.
// This includes two passes over the logits, not just label lookup.
// The Decode slot in gen1-224-sim.csv measures this work separately.
void GraphNodeClassification::Decode(int) {
    const auto &d=*(const Decoder *)model->state;
    const int8_t *q=model->ptr(model->config.heads[0]);
    // Rank raw signed logits. Strict comparison keeps lower class IDs
    // first on INT8 ties, making PC/target comparisons deterministic.
    int best[TopK];
    for(int &id:best) id=-1;
    for(int i=0;i<(int)Classes;i++) {
        int j=TopK;
        while(j && (best[j-1]<0 || q[i]>q[best[j-1]])) {
            if(j<TopK) best[j]=best[j-1];
            --j;
        }
        if(j<TopK) best[j]=i;
    }
    // The denominator includes every class. A softmax of just the five
    // winners would inflate the displayed confidence on ambiguous scenes.
    float sum=0;
    const int hi=q[best[0]];
    for(unsigned i=0;i<Classes;i++) sum+=d.expMinus[hi-q[i]];
    const float inv=1.f/sum;
    for(int i=0;i<TopK;i++) {
        int id=best[i];
        top[i]={id,d.expMinus[hi-q[id]]*inv,d.label[id]};
    }
}
