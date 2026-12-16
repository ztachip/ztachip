//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except IN compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to IN writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../../../base/zta.h"
#include "../kernels/equalize.h"
#include "../../color/kernels/color.h"
#include "equalize_ref.h"

// kernel_equalize_exe replaces apps/equalize/kernels/equalize.m. There is
// no standalone reference kernel. vision_ai.cpp constructs GraphNodeEqualize
// so the linker needs this entry point even when the graph skips that node.
//
// Count each input plane before applying the optional stream processor (SPU)
// table. GraphNodeEqualize expects two consecutive arrays per plane, high
// bins followed by low bins. Each count is high * HISTOGRAM_HI_FACTOR + low.
// Reuse the color reference kernel to copy or remap the pixels into output.

void kernel_ref_equalize_exe(unsigned int req, uintptr_t input, uintptr_t histogram,
                         uintptr_t output, int channels, uintptr_t table, int w, int h) {
    const int bins = kHistogramBinSize * VECTOR_WIDTH;
    const size_t pixels = (size_t)w*h;
    int16_t *result = (int16_t *)histogram;
    for (int c = 0; c < channels; ++c) {
        const uint8_t *src = (const uint8_t *)input + c*pixels;
        memset(result, 0, 2*bins*sizeof(*result));
        for (size_t i = 0; i < pixels; ++i) {
            int bin = src[i] >> kHistogramBinBit;
            if (++result[bins+bin] == HISTOGRAM_HI_FACTOR) {
                ++result[bin];
                result[bins+bin] = 0;
            }
        }
        result += 2*bins;
        kernel_ref_copy_exe(req, (uintptr_t)src, output + c*pixels, w, h,
                            kChannelFmtSingle, kChannelColorMono, kChannelFmtSingle,
                            kChannelColorMono, w, h, 0, 0, 0, 0, w, h, table);
    }
}