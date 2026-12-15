#ifndef ZTACHIP_SIM_PC_H
#define ZTACHIP_SIM_PC_H

// PC interface for the board application. All source paths are relative to SW/.
//
// sim_pc/base/CMakeLists.txt defines ZTA_SIM for both Windows and Linux.
// With that flag, src/soc.h includes this file in place of its register
// definitions. These headers declare the functions shared by both builds.
//
//   src/soc.h       Display, camera, push button and UART
//   base/ztalib.h   Shared memory and accelerator jobs
//   base/net.h      NetTftpDownload
//
// Keep those declarations in their original headers. The PC build links
// sim_pc.c to supply the same symbols. Only PC startup, replacements for
// board inlines/macros and the equalization kernel need declarations here.
// SDL types stay private to sim_pc.c so graph nodes can use the board API.

#include "../../base/types.h"

#ifdef __cplusplus
extern "C" {
#endif

// PC only. sim_pc/main.cpp changes to the board asset directory (fs/), then
// calls SimPcInit(), GdiInit() and ztachip_demo() from src/vision_ai.cpp.
// SimPcInit replaces the device setup sequence in src/main.cpp. The PC needs
// neither ztaInit for accelerator startup nor NetInit for Ethernet.
//
// bitmap    First frame, also available before the first capture is ready.
// bitmap2   Optional second picture. F2 switches between the two loaded
//           images once per press. Each capture repeats the selected image
//           until the next press. Pass NULL for a fixed camera with F2 disabled.
// modelDir  Directory containing the SIM_PC ZUF files. The path is copied
//           here and the files are opened later by NetTftpDownload.
// Call once on the demo thread. Start the demo only on ZtaStatusOk.
// On failure SimPcInit prints a diagnostic and returns ZtaStatusFail.
ZtaStatus SimPcInit(const char *bitmap, const char *bitmap2, const char *modelDir);

// Replaces the inline DisplayGetBuffer in src/soc.h. The caller borrows
// the writable RGB24 pixels and calls DisplayUpdateBuffer to present them.
// The simulator owns the buffer until shutdown, even if the window resizes.
uint8_t *DisplayGetBuffer(void);

// Function equivalents of the timer and cache macros in src/soc.h.
// Both counters wrap at 32 bits. Use unsigned subtraction for elapsed time.
uint32_t TimeGet(void);    // milliseconds
uint32_t Time2Get(void);   // 120 MHz ticks

// CPU reference kernels share the caller's memory, so no flush is needed.
void FLUSH_DATA_CACHE(void);

// apps/equalize/kernels/equalize.h selects this declaration for ZTA_SIM.
// It matches the argument order of kernel_equalize_exe in equalize.m.
// Only addresses need uintptr_t to preserve full pointers on a 64-bit PC.
// The request ID and dimensions retain their original types.
void kernel_equalize_exe(unsigned int req, uintptr_t input, uintptr_t histogram,
                         uintptr_t output, int channels, uintptr_t table, int w, int h);

#ifdef __cplusplus
}
#endif
#endif
