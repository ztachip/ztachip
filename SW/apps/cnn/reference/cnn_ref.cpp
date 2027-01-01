// SPDX-License-Identifier: Apache-2.0
#include "../kernels/cnn.h"
#include <algorithm>

// Exact integer interpolation used by HW/src/pcore/stream.vhd. The model
// contains a one-stream bundle with the count at word zero.
// PC oracle for the SPU. Index by the signed 12-bit code and reproduce the hardware
// slope rounding, including at segment boundaries.
static int8_t remap(const int16_t *table, float v) {
    int x = (int)std::min(2047.f, std::max(-2048.f, v));
    const int16_t *segment = table + 1 + ((x & 4095) >> 5) * 2;
    return int8_t(segment[1] + ((segment[0] * (x & 31) + 16) >> 5));
}

// Address the stored filter layout directly. Independent scalar MACs expose byte
// swaps and padding errors without duplicating the accelerated tile order.
void ref_cnn_conv(const CnnConv *p, const int8_t *src, int8_t *dst, int first, int end) {
    const int h = p->size, out = h / p->stride, k = p->k;
    const int pitch = p->depthwise ? 1 : ((p->ci + 15) & ~15);
    const bool paired=p->extended && p->k==1 && !p->depthwise;
    const bool packed = paired || cnnPacked3x3(p) ||
                        cnnUsePointwise(p->ci,k,p->stride,p->depthwise);
    for (int y = first; y < end; ++y) for (int x = 0; x < out; ++x) {
        for (int c = 0; c < p->co; c += 8) {
            int32_t acc[8] = {};
            const int8_t *w = p->weight + c * k*k * pitch;
            for (int t = 0; t < k*k; ++t, w += pitch*8) {
                int iy = y*p->stride + t/k - k/2, ix = x*p->stride + t%k - k/2;
                bool pad = iy < 0 || ix < 0 || iy >= h || ix >= h;
                const int8_t *a = pad ? nullptr : src + (iy*h + ix)*p->ci;
                if (p->depthwise) {
                    for (int i=0; i<8; ++i) acc[i] += (pad ? p->zero : a[c+i]) * w[i];
                } else {
                    for (int ic=0; ic<p->ci; ++ic) {
                        int value = pad ? p->zero : a[ic];
                        for (int i=0; i<8; ++i) {
                            int offset = packed ? (ic/2)*16+2*i+(ic&1) : ic*8+i;
                            // Vector layout advances ALL output channels after
                            // each 16 inputs. Do not use the spatial c*pitch
                            // origin when reading a one-pixel projection.
                            int weight=paired && h==1 ?
                                p->weight[((ic/16)*p->co+c)*16+offset%128] : w[offset];
                            acc[i] += value * weight;
                        }
                    }
                }
            }
            for (int i=0; i<8; ++i) {
                float scaled = float(acc[i]) * p->scale[c+i] + p->bias[c+i];
                dst[(y*out+x)*p->co+c+i] = remap(p->spu+(p->spu[0]==4?256*((c+i)/4):0), scaled);
            }
        }
    }
}
