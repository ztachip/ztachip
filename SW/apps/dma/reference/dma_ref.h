// SPDX-License-Identifier: Apache-2.0
#pragma once

// Byte inputs repeat every 64 elements. Word inputs use the full index.
// PCORE adds one to each element while the SRAM path copies it unchanged.
static inline int dma_ref_byte(int index, int seed, int increment) {
    return (index & 63) + seed + increment;
}
static inline int dma_ref_word(int index, int seed, int increment) {
    return index + seed + increment;
}
