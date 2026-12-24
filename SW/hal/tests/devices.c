// SPDX-License-Identifier: Apache-2.0
#include "../hal.h"
void irqCallback(void) {}
int main(void) {
    if (HalInit() != ZtaStatusOk) return 1;
    if (HalCapabilities() != (HAL_BUTTON | HAL_LED | HAL_UART)) return 2;
    LedSetState(PushButtonGetState() ? 13 : 2);
    for (int i=0; i<3; ++i) {
        while (!UartReadAvailable()) {}
        uint8_t value = UartRead();
        while (!UartWriteAvailable()) {}
        UartWrite(value);
    }
    return 0;
}
