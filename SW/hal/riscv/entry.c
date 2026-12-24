// SPDX-License-Identifier: Apache-2.0
// The freestanding RV32 runtime has no C++ startup library. Supply the same
// defaults as src/main.cpp when a project provides only main(). A project's
// own interrupt handler or runtime definitions take precedence.
void *__dso_handle __attribute__((weak)) = 0;
__attribute__((weak)) void irqCallback(void) {}
