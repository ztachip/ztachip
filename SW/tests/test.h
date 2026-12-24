// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif
extern volatile uint32_t kernel_passes;
extern volatile int kernel_error_index, kernel_expected, kernel_actual;
extern const char *volatile kernel_current;
void test_fail(int index, int expected, int actual) __attribute__((noreturn));
#ifdef __cplusplus
}
#endif

// Legacy tests without an element index report their source location instead.
#define TEST_FAIL() test_fail(-2, __LINE__, 0)
