// Bare-metal RV32. No board I/O, filesystem, model or reference code.
#include "base/ztalib.h"
#include "apps/resize/kernels/resize.h"
#include "hal/hal.h"
#include "resize_data.h"

alignas(4096) uint8_t resize_temp[sh][dw];
alignas(4096) uint8_t resize_output[dh][dw];

extern "C" void irqCallback() {}
extern "C" __attribute__((noinline)) void resize_done() {
    asm volatile("nop");
}

int main() {
    if (HalInit() != ZtaStatusOk) return 1;
    FLUSH_DATA_CACHE();
    kernel_resize_exe(ztaGetNextJobId(0), uintptr_t(resize_input),
                      uintptr_t(resize_output), uintptr_t(resize_temp),
                      uintptr_t(wx), uintptr_t(wy), uintptr_t(ix), uintptr_t(iy),
                      nx, ny, uintptr_t(spu), 1, sw, sh, dw, dh, sx, sy);
    while (!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    resize_done();
    return 0;
}
