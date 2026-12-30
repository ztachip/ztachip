#ifndef ZTACHIP_SIM_PC_H
#define ZTACHIP_SIM_PC_H

// Legacy PC startup. The common device API is declared by the HAL.
#include "../../hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

// Headless graph tests can select the input directory without starting video.
void SimPcSetModelDirectory(const char *root);

// PC only. HalVideoInit calls this after the application resolves its paths.
// Video startup is independent of the vision demo's model and label files.
//
// bitmap    First frame, also available before the first capture is ready.
// bitmap2   Optional second picture. F2 switches between the two loaded
//           images once per press. Each capture repeats the selected image
//           until the next press. Pass NULL for a fixed camera with F2 disabled.
// modelDir  SW/models, or an override directory containing the ZUF files
//           directly. NetTftpDownload opens each file on demand.
// Call once on the demo thread. Start the demo only on ZtaStatusOk.
// On failure SimPcInit prints a diagnostic and returns ZtaStatusFail.
ZtaStatus SimPcInit(const char *bitmap, const char *bitmap2, const char *modelDir);

// Collect input and close requests without consuming the F1 button.
void SimPcServiceEvents(void);

#ifdef __cplusplus
}
#endif
#endif
