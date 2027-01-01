// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>

// Strides, offsets and widths in INT8 channels. Each route copies a slice
// of every pixel in source order. NULL stream means identity conversion.
typedef struct {
    const int8_t *src;
    int pitch, offset, width;
    const int16_t *stream;
} CnnRoute;

typedef struct {
    int16_t v[8];
} CnnAdd;

// A channel operation multiplies an INT32 sum by twice its real scale
// ratio. FPU truncation followed by a sign-aware shift rounds ties away
// from zero. Compute ratios at load time, never inside the frame loop.
typedef struct {
    int pixels, channels, zero, otherZero, outZero;
    float twice;
} CnnChannel;

#ifdef __cplusplus
extern "C" {
#endif
// Attention stages are ordered with the LLM kernels. No callback until the scheduled rows finish.
void kernel_cnn_yolo_psa(const int8_t *input,int first,int zx,float score,float negativeZero,
                     float twiceRatio,int8_t *keys,const int16_t *clip,int zy,int8_t *out);
void kernel_cnn_yolo_qkv(const int8_t *src,int count,int padded,int head,int zero,uint16_t *out);
void kernel_cnn_yolo_result(const uint16_t *src,int rows,float ratio,int zero,const int16_t *clip,int8_t *dst);
void kernel_cnn_move(uint32_t job,const CnnRoute *p,int count,int pixels,int pitch,int8_t *dst);
void kernel_cnn_up(uint32_t job,const CnnRoute *p,int rows,int cols,int8_t *dst);
void kernel_cnn_add(uint32_t job,const CnnAdd *p,const int16_t *clip,int count,const int8_t *a,const int8_t *b,int8_t *dst);
void kernel_cnn_pool(uint32_t job,int side,const int8_t *src,int8_t *tmp,int8_t *dst,const int16_t *stream);
void kernel_cnn_rgb(uint32_t job,const uint8_t *src,int8_t *dst,int pixels,const int16_t *maps);
void kernel_cnn_channel(uint32_t job,const CnnChannel *p,const int8_t *src,const int8_t *gate,
                        int8_t *dst,const int16_t *clip);
void kernel_cnn_pack(uint32_t job,const uint8_t *src,int8_t *dst,int pixels,const int16_t *stream);
void kernel_cnn_yolo_max(uint32_t job,const int8_t *src,int8_t *maxima,int bytes);
#ifdef __cplusplus
}
#endif
