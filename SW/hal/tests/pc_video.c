// SPDX-License-Identifier: Apache-2.0
// Test the PC driver with real BMPs, simulated key presses and an offscreen window.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include "../hal.h"
#include "../../sim_pc/base/sim_pc.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "HAL check failed at line %d: %s\n", __LINE__, #expr); \
    return 1; } } while (0)

static int key(SDL_Keycode code) {
    SDL_Event e = {0};
    e.type = SDL_KEYDOWN;
    e.key.keysym.sym = code;
    return SDL_PushEvent(&e);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    const HalVideoConfig video = {argv[1], argv[2], NULL};
    CHECK(HalInit() == ZtaStatusOk);
    CHECK(HalHas(HAL_CAMERA | HAL_DISPLAY | HAL_TIMER | HAL_UART | HAL_BUTTON));
    CHECK(!HalHas(HAL_ETHERNET) && !HalHas(HAL_LED));
    CHECK(!DisplayGetBuffer() && !CameraGetCapture() && !CameraCaptureReady());
    const HalVideoConfig missing = {"missing-frame-for-hal-test.bmp", NULL, NULL};
    CHECK(HalVideoInit(&missing) == ZtaStatusFail);
    CHECK(!DisplayGetBuffer() && !CameraGetCapture() && !CameraCaptureReady());
    CHECK(HalVideoInit(&video) == ZtaStatusOk);
    CHECK(CameraCaptureReady());
    const uint8_t *first = CameraGetCapture();
    uint8_t *display = DisplayGetBuffer();
    CHECK(first && display && first != display);
    const size_t size = WEBCAM_WIDTH * WEBCAM_HEIGHT * 3u;
    memcpy(display, first, size);
    CHECK(DisplayUpdateBuffer() == ZtaStatusOk);
    CHECK(key(SDLK_F2) == 1);
    CHECK(PushButtonGetState() == 0);
    CHECK(CameraCaptureReady());
    const uint8_t *second = CameraGetCapture();
    CHECK(second && memcmp(first, second, size) != 0);
    CHECK(key(SDLK_F1) == 1);
    // Servicing the window at a MicroPython prompt must collect the event
    // and leave the one-shot button available to the next user script.
    SDL_Delay(20);
    SimPcServiceEvents();
    CHECK(!SDL_HasEvent(SDL_KEYDOWN));
    CHECK(PushButtonGetState() != 0 && PushButtonGetState() == 0);
    CHECK(key(SDLK_RETURN) == 1);
    CHECK(PushButtonGetState() == 0);
    CHECK(UartReadAvailable() && UartRead() == '\r' && !UartReadAvailable());
    return 0;
}
