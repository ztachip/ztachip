// SPDX-License-Identifier: Apache-2.0
// SDL and the BMP loader stay private to the desktop drivers.
#include "../hal.h"
#include <stddef.h>
#include <stdlib.h>
#include "../../sim_pc/base/sim_pc.h"

#ifndef ZTA_SIM
#error "The PC HAL requires ZTA_SIM and the reference kernels"
#endif

uint32_t HalCapabilities(void) {
    return HAL_CAMERA | HAL_DISPLAY | HAL_BUTTON | HAL_UART | HAL_TIMER;
}

ZtaStatus HalVideoInit(const HalVideoConfig *config) {
#ifdef ZTA_CAMERA_DIR
    if (!config) {
        const char *image = getenv("ZTA_CAMERA");
        const char *models = getenv("ZTA_MODELS");
        return SimPcInit(image && *image ? image : ZTA_CAMERA_DIR "/camera.bmp",
                         image && *image ? NULL : ZTA_CAMERA_DIR "/camera2.bmp",
                         models && *models ? models : ZTA_MODEL_DIR);
    }
#endif
    const char *bmp = config && config->cameraFile ? config->cameraFile : "camera.bmp";
    const char *second = config ? config->secondCameraFile : NULL;
    const char *models = config && config->modelDirectory ? config->modelDirectory : ".";
    return SimPcInit(bmp, second, models);
}
