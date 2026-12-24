// SPDX-License-Identifier: Apache-2.0
// Shared by FPGA and Verilator. Neither operation uses a board peripheral.
#ifndef ZTACHIP_HAL_RISCV_RUNTIME_H
#define ZTACHIP_HAL_RISCV_RUNTIME_H

#include "../../base/ztalib.h"

static inline ZtaStatus HalInit(void) {
    ztaInit();
    return ZtaStatusOk;
}

// VexRiscv-specific instruction. Keep memory operations on their own side
// of the cache flush even when building optimized firmware.
static inline void FLUSH_DATA_CACHE(void) {
    __asm__ volatile (".word 0x500F" ::: "memory");
}
#endif
