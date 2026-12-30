// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdio.h>
#include "../apps/gdi/gdi.h"
#ifdef ZTA_SIM
#include <chrono>
#include <thread>
#endif

// Report at the application boundary. Open/Create can reject an otherwise
// readable ZUF after checking its model identity, tensor layout or weights.
// Keep the loader's detailed reason on UART and give both outputs the same
// recovery steps. PC Sim reads local files and only the FPGA needs TFTP.
inline void reportModelError(const char *id, bool autoAdvance = false) {
    char title[96];
    snprintf(title,sizeof(title),"%s missing or incompatible",id && *id ? id : "Model");
    const char *lines[] = {
        title,
        "Select it in ZTA Control > Model.",
        "For FPGA, check Copy to TFTP and",
        "choose the TFTP server directory.",
        "TFTP must be on 10.10.10.10.",
        "Click Generate, then rerun the app."
    };
    for(const char *line : lines)
        printf("%s\r\n",line);
    fflush(stdout);

    uint8_t *screen = DisplayGetBuffer();
    if(!screen || !GdiFont) return;
    memset(screen,0,3*DISPLAY_WIDTH*DISPLAY_HEIGHT);
    const int lineCount = sizeof(lines)/sizeof(lines[0]);
    int row = DISPLAY_HEIGHT/2 - lineCount*ALPHABET_DIM;
    for(const char *line : lines) {
        GdiDrawText(line,row,ALPHABET_DIM);
        row += 2*ALPHABET_DIM;
    }
    FLUSH_DATA_CACHE();
    DisplayUpdateBuffer();

    // MicroPython leaves the message visible at the REPL. The bare-metal
    // carousel would immediately paint the next app over it. Let the user
    // skip the reading time with the button (F1 in PC Sim).
    if(autoAdvance) {
        constexpr uint32_t readTimeMs = 8000;
        const uint32_t start = TimeGet();
        while(TimeGet()-start < readTimeMs && !PushButtonGetState()) {
#ifdef ZTA_SIM
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
        }
    }
}
