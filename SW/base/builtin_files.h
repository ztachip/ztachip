// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The same immutable bytes that newlib exposes through open/read. No file
// descriptor, SD access or heap allocation. The view lives for the whole
// program. Unknown names return NULL and a size of zero.
const uint8_t *ztaBuiltinFile(const char *name, size_t *bytes);

#ifdef __cplusplus
}
#endif
