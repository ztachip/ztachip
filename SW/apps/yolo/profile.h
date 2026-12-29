// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../hal/hal.h"
#include "../../base/ztalib.h"
#include <string.h>

// The loader accepts exactly 131 operations. Store the samples in the model,
// off the small RV32 stack. Each interval belongs to exactly one bucket.
struct YoloProfile {
    enum { NumOps=131, Color=NumOps, Resize, Pack, Decode, Camera, Other, NumSlots };
    struct Sample {
        uint64_t ticks;
        unsigned calls;
    } samples[NumSlots];
    bool active=false;
    uint32_t last;

    // Start a fresh sample so idle time between frames cannot leak into the first
    // slot.
    void begin() {
        memset(samples,0,sizeof(samples));
        active=true;
        last=Time2Get();
    }

    // Use an unsigned delta between adjacent marks. A frame may exceed the
    // 32-bit counter period (34.36 s at 125 MHz). The totals use 64 bits.
    // Attribute elapsed ticks to the completed interval, then restart from the same
    // timestamp.
    void mark(unsigned slot) {
        if(!active) return;
        uint32_t now=Time2Get();
        samples[slot].ticks+=uint32_t(now-last);
        ++samples[slot].calls;
        last=now;
    }

    // Only the sampled detection drains each submitted slice. Otherwise
    // work remains asynchronous, exactly as in the camera demo.
    // Drain the profiled slice so time spent waiting for hardware is charged to its
    // owner.
    void complete(unsigned slot,int queue) {
        if(!active) return;
        while(!ztaIsJobQueueDone(queue)) {}
        mark(slot);
    }
    // Close the measured window before generating any output.
    void end() {
        mark(Other);
        active=false;
    }
};
