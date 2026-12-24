// SPDX-License-Identifier: Apache-2.0
// PC and Verilator have no EthernetLite device.
#include "hal.h"
#include "../base/net.h"

ZtaStatus NetInit(uint32_t ip) {
    (void)ip;
    return ZtaStatusUnsupported;
}
#ifndef ZTA_VERILATOR
void LedSetState(uint32_t state) { (void)state; }
#endif
ZtaStatus EthernetLiteInit(uint8_t *mac) {
    (void)mac;
    return ZtaStatusUnsupported;
}
int EthernetLiteSend(uint8_t *pkt, int len) {
    (void)pkt; (void)len;
    return -1;
}
int EthernetLiteReceive(uint8_t *pkt, int len) {
    (void)pkt; (void)len;
    return -1;
}
