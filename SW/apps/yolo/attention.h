// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>

// Two consecutive [Q32 K32 V64] groups per token. Process steps in order.
// The 10x10 fast path issues two rows per call, one per hart.
struct YoloAttention {
    struct Factors {
        float score, twiceRatio, negativeZero;
    };
    // Hoist 1/sqrt(32) and tensor scales out of the dot products. The factor two
    // preserves signed half ties before integer rounding.
    static Factors factors(int zx,float sx,float sy) {
        return {sx*sx*0.1767766953f,2.f*(sx/sy),-float(zx)};
    }

    int grid, inputZero, outputZero;
    Factors scales;
    const int8_t *input;
    int8_t *output;
    void *workspace; // 4096-byte aligned
    // Only K needs an external staging page for the 10x10 fast path. Other grids also
    // need padded BF16 values.
    static constexpr unsigned bytes(int grid) {
        // One transposed, padded INT8 key tensor. Larger and smaller
        // resolutions retain the original BF16 QKV path.
        return grid==10 ? 4096 : 4096 + ((grid*grid+7)&~7)*128*sizeof(uint16_t);
    }
    const int16_t *clip;
    // Gen1 320 board total for PSA layer 055, both heads / 10 calls, 3415 us.
    // Keep query groups in head order. Step zero of each head rebuilds the transposed
    // keys.
    int steps() const { return grid==10 ? 10 : 2*grid; }
    void run(int step) const;
};
