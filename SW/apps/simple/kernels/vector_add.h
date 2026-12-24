// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "base/ztalib.h"

// Gen1 sends 4 cores x 16 threads x 4 vectors x 8 lanes = 2048 INT16s
// per transfer. Each block occupies exactly one 4 KiB page.
enum {
    VECTORS_PER_THREAD = 4,
    BLOCK_SIZE = NUM_PCORE * NUM_THREAD_PER_CORE * VECTORS_PER_THREAD * VECTOR_WIDTH,
#ifdef ZTA_SMALL_SIM
    BLOCKS_PER_HART = 1,  // The VHDL testbench has only 128 KiB of RAM.
#else
    BLOCKS_PER_HART = 5,
#endif
    LENGTH = 2 * BLOCKS_PER_HART * BLOCK_SIZE
};

#ifdef __cplusplus
extern "C"
#endif
void vector_add(uint32_t job, int16_t *x, int16_t *y, int16_t *z);
