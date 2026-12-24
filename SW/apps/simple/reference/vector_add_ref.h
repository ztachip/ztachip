// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>

// Fixed input vectors let the C++ compiler evaluate this reference before
// simulation. The accelerator still performs the actual addition at runtime.
constexpr void kernel_ref_vector_add(const int16_t *x, const int16_t *y,
                                     int16_t *z, int count) {
    for (int i = 0; i < count; ++i) z[i] = x[i] + y[i];
}
