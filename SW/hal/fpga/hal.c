// SPDX-License-Identifier: Apache-2.0
// The existing FPGA drivers in src/soc.cpp own the APB devices.
#include "../hal.h"
#include "registers.h"

uint32_t HalCapabilities(void) {
    return HAL_CAMERA | HAL_DISPLAY | HAL_BUTTON | HAL_UART | HAL_TIMER |
           HAL_LED | HAL_ETHERNET;
}

ZtaStatus HalVideoInit(const HalVideoConfig *config) {
    (void)config;
    ZtaStatus rc = DisplayInit(DISPLAY_WIDTH, DISPLAY_HEIGHT);
    if (rc != ZtaStatusOk)
        return rc;
    return CameraInit(WEBCAM_WIDTH, WEBCAM_HEIGHT);
}

uint8_t *DisplayGetBuffer(void) { return DisplayCanvas; }
uint32_t TimeGet(void) { return APB[APB_TIME_GET]; }
uint32_t Time2Get(void) { return APB[APB_TIME2_GET]; }
