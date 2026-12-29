// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../base/zuf.h"

// Both halves of SmolVLM2 use 32-weight quantization blocks. A correct
// family name alone does not tell the kernel how bytes within each block
// are ordered. Check all four fields before taking any weight views.
inline bool smolWeightLayout(ZUF &file, uint32_t layout) {
    uint32_t n, *v;
    const uint32_t width=layout ? 8 : 1;
    if(!file.ReadArrayU32("zta.weight_layout",n,&v) || n!=4 ||
       v[0]!=layout || v[1]!=width || v[2]!=width || v[3]!=32) {
        printf("Incompatible SmolVLM2 weight layout. Expected %s with block size 32.\r\n",
               layout ? "packed PCORE" : "row-major PC");
        return false;
    }
    return true;
}
