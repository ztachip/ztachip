// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// NHWC signed bytes. K = 1, 3, 5 or 7. Dense inputs padded to a multiple of
// 16 only in the weight file. Depthwise uses one input per output channel.
// Parameters point into the immutable model, never into a repacked buffer.
typedef struct {
    int size, ci, co, k, stride, depthwise, zero;
    const int8_t *weight;      // See the packed v3 filter order below.
    const float *scale, *bias; // per output channel, in SPU input units
    const int16_t *spu;       // count + 128 pairs of (slope, intercept)
    // Schema 1 keeps the legacy unpacked 16-channel fallback. Schema 2
    // packs every pointwise filter. One-pixel layers store strips of
    // 16 inputs across all outputs, matching the thread-parallel GEMV.
    int extended;
} CnnConv;

void cnnVector(const CnnConv *p,const int8_t *src,int8_t *dst);

// The v3 dense 3x3 and pointwise paths use [co/8][k*k][pitch/2][8][2].
// Each word carries consecutive input channels of the same output lane.
// Other filters keep [co/8][k*k][pitch][8], with pitch=1 for depthwise.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// This predicate is a file layout contract. Keep it synchronized with dense_pairs in
// SW/models/tools/cnn/quant.py and the reference reader.
static inline int cnnPacked3x3(const CnnConv *p) {
    return p->k==3 && !p->depthwise && (p->co==16 || p->co%32==0) &&
           (p->ci%16==0 || (p->ci==3 && p->stride==2 && p->size%2==0));
}

// A four-row slice reduces the number of spatial tiles on 8-, 10-,
// 20- and 40-wide maps. The last two rows of a 10x10 stay horizontal.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// Verilator measured 240.621 to 174.793 ms over the original 20 affected layers.
// Avoid padding short rows to 16 pixels. The dispatcher can also select the later
// 3x10 schedule.
static inline int cnnUse4x4(int out,int ci,int co,int k,int depthwise) {
    return !depthwise && k==3 && (out%4==0 || out==10) && out%16!=0 &&
           ci%32==0 && co%32==0;
}

// The pointwise program accepts the packed pairs used by the v3 model.
// Gen1 320 board total for Conv1x1, 41 layers, 87081 us.
// Match pointwise_packed in the converter. The reduction must fit the available bank
// schedule without splitting an input pair.
static inline int cnnUsePointwise(int ci,int k,int stride,int depthwise) {
    return k==1 && stride==1 && !depthwise &&
           ((ci>=32 && ci%32==0) || ci==48 || ci==80);
}

// Gen1 320 board total for 13 depthwise layers, 8635 us.
// Select only stride and tap patterns with a matching PCORE address generator. Packed
// 3x3 cases are selected separately inside the dispatcher.
static inline int cnnUseDepthwise(int k,int stride,int depthwise) {
    return depthwise && (((k==3 || k==5) && (stride==1 || stride==2)) || (k==7 && stride==1));
}
void cnnPackedDepthwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end);
void cnnDepthwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end);
void cnnPointwise(const CnnConv *p,const int8_t *src,int8_t *dst,int first,int end);

// Submit the half-open output row range [first,end). One job per call.
void kernel_cnn_conv(uint32_t job, const CnnConv *p, const int8_t *src,
                      int8_t *dst, int first, int end);
void ref_cnn_conv(const CnnConv *p, const int8_t *src, int8_t *dst, int first, int end);
#ifdef __cplusplus
}
#endif
