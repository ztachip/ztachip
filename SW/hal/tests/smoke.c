// SPDX-License-Identifier: Apache-2.0
// One headless application for all three HALs. No camera or window required.
#include "../hal.h"
#include "../../base/ztalib.h"
#include <stddef.h>

volatile int hal_test_result = -1;
volatile uint32_t hal_test_devices;

void irqCallback(void) {}
#ifdef __GNUC__
__attribute__((noinline))
#endif
void hal_test_done(void) {
    (void)hal_test_result;
}

static int check(void) {
    if (HalInit() != ZtaStatusOk) return 1;
    hal_test_devices = HalCapabilities();
    if (!HalHas(HAL_CAMERA | HAL_DISPLAY)) {
        if (HalVideoInit(NULL) != ZtaStatusUnsupported ||
            CameraInit(WEBCAM_WIDTH, WEBCAM_HEIGHT) != ZtaStatusUnsupported ||
            DisplayInit(DISPLAY_WIDTH, DISPLAY_HEIGHT) != ZtaStatusUnsupported ||
            DisplayUpdateBuffer() != ZtaStatusUnsupported) return 2;
        if (CameraCaptureReady() || CameraGetCapture() || DisplayGetBuffer()) return 3;
    }
    if (!HalHas(HAL_UART) && (UartReadAvailable() || UartWriteAvailable())) return 4;
    if (!HalHas(HAL_ETHERNET) && EthernetLiteInit(NULL) != ZtaStatusUnsupported) return 5;
    if (!ztaIsJobQueueDone(0)) return 6;
    ZTA_SHARED_MEM mem = ztaAllocSharedMem(64);
    if (!mem) return 7;
    volatile uint32_t *word = (volatile uint32_t *)ZTA_SHARED_MEM_VIRTUAL(mem);
    *word = 0x5a544148;
    FLUSH_DATA_CACHE();
    int rc = (*word == 0x5a544148) ? 0 : 8;
    ztaFreeSharedMem(mem);
    return rc;
}

int main(void) {
    hal_test_result = check();
    hal_test_done();
    return hal_test_result;
}
