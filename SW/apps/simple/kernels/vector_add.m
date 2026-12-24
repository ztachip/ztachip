// SPDX-License-Identifier: Apache-2.0
#include "vector_add.h"
#include "vector_add.p.img"

>DECLARE_MODULE;

// Both HARTs receive the same three DDR addresses.
typedef struct {
    uint32_t x, y, z;
} Buffers;

static void add_blocks(void *arg, int hart) {
    Buffers *buf = (Buffers *)arg;

    // HART 0 takes even blocks and HART 1 takes odd blocks.
    // Alternating HARTs keeps the input streams in address order.
    for (int block = hart; block < 2 * BLOCKS_PER_HART; block += 2) {
        int first = block * BLOCK_SIZE;
        int last = first + BLOCK_SIZE - 1;  // Both endpoints are included.

        // Load one block of x and y into this HART's PCORE registers.
        > DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].vadd::x[:][:]
        >     <= DTYPE(INT16) MEM(buf->x)[first:last];
        > DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].vadd::y[:][:]
        >     <= DTYPE(INT16) MEM(buf->y)[first:last];

        // Queue the add. While it runs, the other HART can transfer data
        // using its own registers. Yield before requesting this result.
        > EXE_LOCKSTEP(vadd::add, NUM_PCORE);
        ztaTaskYield();

        // When this HART resumes, store its own result in DDR.
        > DTYPE(INT16) MEM(buf->z)[first:last]
        >     <= DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].vadd::z[:][:];
    }
}

void vector_add(uint32_t job, int16_t *x, int16_t *y, int16_t *z) {
    Buffers buf = {(uint32_t)x, (uint32_t)y, (uint32_t)z};
    ztaInitPcore(zta_pcore_img);
    ztaDualHartExecute(add_blocks, &buf);
    ztaJobDone(job);
}
