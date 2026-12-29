// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "move.h"

// Build once from the resident tensor metadata. Do not round each branch
// independently before an Add. The int32 accumulator rounds their sum.
// Precompute once at model load. The first pair of constants centers signed inputs
// and the last pair provides the output zero point and Q15 rounding bias.
inline YoloAdd yoloAdd(int zx,int zy,int mx,int my,int zo) {
    return {{(int16_t)zx,(int16_t)zy,(int16_t)(mx>>15),(int16_t)(my>>15),
             (int16_t)(mx&32767),(int16_t)(my&32767),(int16_t)zo,16384}};
}

// Map signed 12-bit SPU inputs to saturated signed bytes. The hardware indexes
// segments by the unsigned bit pattern, so negative segments occupy the upper half.
inline void yoloClipTable(int16_t *p) {
    *p++=1;
    for(int i=0;i<128;i++) {
        int x=(i<64?i:i-128)*32;
        *p++=(x>=-128 && x<128)?32:0;
        *p++=x< -128?-128:x>127?127:x;
    }
}

// Convert unsigned channel data to a signed byte on store. Only the eight segments
// covering 0 through 255 can be reached.
inline void yoloPackTable(int16_t *p) {
    *p++=1;
    for(int i=0;i<128;i++) {
        *p++=32;
        *p++=i<8 ? i*32-128 : 0;
    }
}

// Use the exact scalar Q15 rounding rule when generating the 256 possible outputs for
// a branch.
inline int yoloCode(int x,int m,int z,int outZero) {
    int q=(((x-z)*m+16384)>>15)+outZero;
    return q < -128?-128:q>127?127:q;
}

// The SPU interpolates a 32-code segment. Scale by 16 on ingress, so
// each pair of INT8 codes lands on the start and midpoint of one segment.
// On egress use twice the delta as the slope: all 256 mappings are exact,
// including offsets and clipping. Identity routes bypass both tables.
// Build once per non-identity route. Two small maps replace a multiply and clamp for
// every byte copied.
inline void yoloRouteTable(int16_t *p,int m,int z,int outZero) {
    *p++=2;
    for(int i=0;i<128;i++) {
        int base=(i<64?i:i-128)*32;
        *p++=512;
        *p++=(base>=-128 && base<128)?base*16:0;
    }
    for(int i=0;i<128;i++) {
        int x=(i<64?i:i-128)*2;
        int a=yoloCode(x,m,z,outZero), b=yoloCode(x+1,m,z,outZero);
        *p++=2*(b-a);
        *p++=a;
    }
}
