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

/**
 * @file color_ref.h
 * @brief CPU reference functions for the two entry points in kernels/color.m.
 *
 * Both functions are synchronous on the PC and RISC-V. They use the same
 * argument order as ../kernels/color.h with native-width addresses. The
 * caller owns the buffers and any stream processor (SPU) table. No hardware
 * job, cache operation or temporary image allocation is required.
 *
 * Coordinates start at the upper left. Widths, heights and offsets count
 * pixels. Three-channel images store either three consecutive bytes per
 * pixel (kChannelFmtInterleave) or three consecutive planes (kChannelFmtSplit).
 * kChannelFmtSingle stores one byte per pixel. The kChannelColor* and
 * kChannelFmt* constants come from ../kernels/color.h.
 */
#ifndef ZTACHIP_COLOR_REF_H
#define ZTACHIP_COLOR_REF_H

#include <stdint.h>

#include "../kernels/color.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * See kernel_copy_exe in ../kernels/color.m and copy in ../kernels/color.p.
 * The crop maps (_x_off,_y_off) to (_dst_x,_dst_y). Equal source, crop
 * and destination dimensions select the linear path and ignore offsets.
 * For split output the planes start _w*_h bytes apart.
 *
 * @param _req_id             Request ID retained for API compatibility.
 * @param _input              Address of the input bytes.
 * @param _output             Address of a separate destination buffer.
 * @param _w                  Width of the copy rectangle.
 * @param _h                  Height of the copy rectangle.
 * @param _src_channel_fmt    Interleaved, split or single-channel layout.
 * @param _src_channel_color  RGB, BGR or monochrome input.
 * @param _dst_channel_fmt    Interleaved, split or single-channel layout.
 * @param _dst_channel_color  RGB, BGR or monochrome output.
 * @param _src_w              Full source row width.
 * @param _src_h              Full source height.
 * @param _x_off              First source column.
 * @param _y_off              First source row. May be negative for padding.
 * @param _dst_x              First destination column.
 * @param _dst_y              First destination row.
 * @param _dst_w              Full destination row width.
 * @param _dst_h              Full destination height.
 * @param _equalize           Zero to copy unsigned bytes directly, or the
 *                            address of a ztaBuildSpuBundle table. Table 0
 *                            maps each channel after color conversion.
 */
extern void kernel_ref_copy_exe(
   unsigned int _req_id,
   uintptr_t _input,
   uintptr_t _output,
   int _w,
   int _h,
   int _src_channel_fmt,
   int _src_channel_color,
   int _dst_channel_fmt,
   int _dst_channel_color,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h,
   uintptr_t _equalize);

/**
 * See kernel_yuyv2rgb_exe in ../kernels/color.m and the yuyv2rgb workers
 * in ../kernels/color.p. The first source column must be even. The crop
 * starts at the output base. The four destination geometry arguments
 * are retained for compatibility. Use kernel_ref_copy_exe for placement.
 *
 * @param _req_id             Request ID retained for API compatibility.
 * @param _input              Address of the YUYV rows, two bytes per pixel.
 * @param _output             Address of a separate 3*_w*_h byte buffer.
 * @param _spu                Address of a ztaBuildSpuBundle table. Table 0
 *                            maps the signed channel results. Zero selects
 *                            the graph's standard UINT8 clamp to [0,255].
 * @param _w                  Number of pixels per output row.
 * @param _h                  Number of output rows.
 * @param _dst_channel_fmt    kChannelFmtInterleave or kChannelFmtSplit.
 * @param _dst_channel_color  kChannelColorRGB or kChannelColorBGR.
 * @param _src_w              Even width of the full YUYV source.
 * @param _src_h              Height of the full source.
 * @param _x_off              Even first source column.
 * @param _y_off              First source row.
 * @param _dst_x              Reserved. Pass 0.
 * @param _dst_y              Reserved. Pass 0.
 * @param _dst_w              Reserved. Pass _w.
 * @param _dst_h              Reserved. Pass _h.
 */
extern void kernel_ref_yuyv2rgb_exe(
   unsigned int _req_id,
   uintptr_t _input,
   uintptr_t _output,
   uintptr_t _spu,
   int _w,
   int _h,
   int _dst_channel_fmt,
   int _dst_channel_color,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_x,
   int _dst_y,
   int _dst_w,
   int _dst_h
);

#ifdef __cplusplus
}
#endif
#endif
