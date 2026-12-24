// SPDX-License-Identifier: Apache-2.0
// Standalone tests use the actual GPIO and UART RTL.
#include "../hal.h"
#include "../../base/net.h"
#include <stddef.h>

#ifndef ZTA_VERILATOR
#error "The Verilator HAL requires ZTA_VERILATOR"
#endif

#define IO(offset) (*(volatile uint32_t *)(0xc0000000u + (offset)))
uint32_t HalCapabilities(void) { return HAL_BUTTON | HAL_LED | HAL_UART; }
uint32_t PushButtonGetState(void) { return IO(4); }
void LedSetState(uint32_t state) { IO(0) = state; }
int UartReadAvailable(void) { return IO(0x30008); }
int UartWriteAvailable(void) { return IO(0x3000c); }
uint8_t UartRead(void) { return IO(0x30000); }
void UartWrite(uint8_t ch) { IO(0x30004) = ch; }

// Unsupported HAL calls never access a peripheral or wait for a response.
uint32_t TimeGet(void) { return 0; }
uint32_t Time2Get(void) { return 0; }
ZtaStatus HalVideoInit(const HalVideoConfig *c) { (void)c; return ZtaStatusUnsupported; }
ZtaStatus DisplayInit(int w,int h) { (void)w; (void)h; return ZtaStatusUnsupported; }
ZtaStatus CameraInit(int w,int h) { (void)w; (void)h; return ZtaStatusUnsupported; }
uint8_t *DisplayGetBuffer(void) { return NULL; }
ZtaStatus DisplayUpdateBuffer(void) { return ZtaStatusUnsupported; }
bool CameraCaptureReady(void) { return false; }
uint8_t *CameraGetCapture(void) { return NULL; }
size_t NetTftpDownload(uint32_t server, char *name, uint8_t *buf, size_t size, bool progress) {
    (void)server; (void)name; (void)buf; (void)size; (void)progress;
    return 0;
}
