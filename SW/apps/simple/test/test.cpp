// SPDX-License-Identifier: Apache-2.0
#include "../kernels/vector_add.h"
#include "tests/test.h"
#include "../reference/vector_add_ref.h"

// Align every block so a transfer cannot cross a 4 KiB AXI boundary.
struct Vectors {
    alignas(4096) int16_t x[LENGTH];
    alignas(4096) int16_t y[LENGTH];
    alignas(4096) int16_t z[LENGTH];
    int16_t expected[LENGTH];
};

constexpr Vectors make_vectors() {
    Vectors v = {};
    for (int i = 0; i < LENGTH; ++i) {
        v.x[i] = i - LENGTH / 2;
        v.y[i] = (i % 7 - 3) * 1000;
        v.z[i] = INT16_MAX;  // An unwritten element will fail the check.
    }
    kernel_ref_vector_add(v.x, v.y, v.expected, LENGTH);
    return v;
}

Vectors data = make_vectors();

// Stop here only after the job has completed.
extern "C" __attribute__((noinline)) void vector_add_done() {
    asm volatile("nop");
}

void run_simple() {
    // A missed write must never look like a pass. The first pass uses the
    // sentinel embedded in the ELF so the measured AXI window stays clean.
    if (kernel_passes) {
        for (int i = 0; i < LENGTH; ++i) data.z[i] = INT16_MAX;
    }
    FLUSH_DATA_CACHE();
    vector_add(ztaGetNextJobId(0), data.x, data.y, data.z);
    while (!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    // Stop before the CPU reads the result to keep AXI profiling clean.
    vector_add_done();
    for (int i = 0; i < LENGTH; ++i) {
        int expected = data.expected[i];
        int actual = data.z[i];
        if (actual != expected) test_fail(i, expected, actual);
    }
}
