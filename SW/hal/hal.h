// SPDX-License-Identifier: Apache-2.0
// Public platform services. The build links one implementation.
// Kernel dispatch and shared-memory/job APIs remain in base/ztalib.h.
#ifndef ZTACHIP_HAL_H
#define ZTACHIP_HAL_H

#include <stdbool.h>
#include <stdint.h>
#include "../base/types.h"

#if (defined(ZTA_SIM) + defined(ZTA_VERILATOR) + defined(ZTA_FPGA)) > 1
#error "Choose only one ztachip platform"
#endif

#define DISPLAY_WIDTH  640
#define DISPLAY_HEIGHT 480
#define WEBCAM_WIDTH   640
#define WEBCAM_HEIGHT  480

#ifdef __cplusplus
extern "C" {
#endif

enum {
    HAL_CAMERA   = 1u << 0,
    HAL_DISPLAY  = 1u << 1,
    HAL_BUTTON   = 1u << 2,
    HAL_UART     = 1u << 3,
    HAL_TIMER    = 1u << 4,
    HAL_LED      = 1u << 5,
    HAL_ETHERNET = 1u << 6
};

// Supported devices, independent of whether they have been opened.
uint32_t HalCapabilities(void);
static inline bool HalHas(uint32_t devices) {
    return (HalCapabilities() & devices) == devices;
}

// Start the compute runtime once, before issuing any jobs. No device I/O.
#ifdef ZTA_SIM
ZtaStatus HalInit(void);
void FLUSH_DATA_CACHE(void);
#else
#include "riscv/runtime.h"
#endif

// Optional host file overrides. The board uses its physical camera.
// NULL selects platform defaults. The application owns these strings.
typedef struct {
    const char *cameraFile;
    const char *secondCameraFile;
    const char *modelDirectory;
} HalVideoConfig;

// Opens the display and camera together, including device-specific setup.
// Check for ZtaStatusUnsupported before entering a frame polling loop.
ZtaStatus HalVideoInit(const HalVideoConfig *config);

// Existing board API. The HAL owns both RGB24 buffers. Get a fresh display
// pointer after presenting and a fresh capture pointer after a ready event.
ZtaStatus DisplayInit(int w, int h);
uint8_t *DisplayGetBuffer(void);
ZtaStatus DisplayUpdateBuffer(void);
ZtaStatus CameraInit(int w, int h);
bool CameraCaptureReady(void);
uint8_t *CameraGetCapture(void);
#ifdef ZTA_FPGA
// After a ready event, exchange the detached capture with the back
// canvas. The returned image is writable until DisplayUpdateBuffer().
// CameraGetCapture() is a spare until the next ready event.
uint8_t *DisplayTakeCapture(void);
#endif

uint32_t PushButtonGetState(void);
void LedSetState(uint32_t state);
int UartReadAvailable(void);
int UartWriteAvailable(void);
uint8_t UartRead(void);
void UartWrite(uint8_t ch);

// Check HAL_TIMER before timing or polling. Both counters wrap at 32 bits.
uint32_t TimeGet(void);
uint32_t Time2Get(void);

ZtaStatus EthernetLiteInit(uint8_t *mac);
int EthernetLiteSend(uint8_t *pkt, int len);
int EthernetLiteReceive(uint8_t *pkt, int len);

#ifdef __cplusplus
}
#endif
#endif
