// Both the firmware and GDB compare each pass to the PC reference.
#include "base/ztalib.h"
#include "apps/resize/kernels/resize.h"
#include "apps/resize/reference/resize_ref.h"
#include "tests/test.h"
#include "resize_data.h"

alignas(4096) uint8_t resize_temp[sh][dw];
alignas(4096) uint8_t resize_output[dh][dw];

static uint8_t expected_temp[sh * dw], expected_output[dh * dw];

extern "C" __attribute__((noinline)) void resize_done() {
    asm volatile("nop");
}

void test_resize_small() {
    // The input is fixed. Compute both reference images once, before the
    // first accelerator job. Let the reference build its own filters.
    static bool ready = false;
    if (!ready) {
        kernel_ref_resize_exe(0, uintptr_t(fixture.input), uintptr_t(expected_output),
                          uintptr_t(expected_temp), 0, 0, 0, 0, 0, 0, 0,
                          1, sw, sh, dw, dh, sx, sy);
        ready = true;
    }
    // Any byte that the kernel fails to write must compare unequal.
    for (int i = 0; i < sh * dw; ++i)
        resize_temp[i / dw][i % dw] = ~expected_temp[i];
    for (int i = 0; i < dh * dw; ++i)
        resize_output[i / dw][i % dw] = ~expected_output[i];
    FLUSH_DATA_CACHE();
    kernel_resize_exe(ztaGetNextJobId(0), uintptr_t(fixture.input),
                      uintptr_t(resize_output), uintptr_t(resize_temp),
                      uintptr_t(fixture.wx), uintptr_t(wy), uintptr_t(ix), uintptr_t(iy),
                      nx, ny, uintptr_t(spu), 1, sw, sh, dw, dh, sx, sy);
    while (!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    resize_done();
    // Error indices follow the same horizontal-then-vertical order as expected.bin.
    for (int i = 0; i < sh * dw; ++i) {
        int actual = resize_temp[i / dw][i % dw];
        if (actual != expected_temp[i]) test_fail(i, expected_temp[i], actual);
    }
    for (int i = 0; i < dh * dw; ++i) {
        int actual = resize_output[i / dw][i % dw];
        if (actual != expected_output[i]) test_fail(sh * dw + i, expected_output[i], actual);
    }
}
