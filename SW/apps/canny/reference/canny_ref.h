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

#ifndef ZTACHIP_CANNY_REF_H
#define ZTACHIP_CANNY_REF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * CPU counterpart of kernel_canny_exe in ../kernels/canny.m.
 * See ../kernels/canny.p for the three per-pixel operations.
 * On PC and RISC-V, pass five separate, aligned 32-bit buffer addresses.
 * All results, including intermediate images, are ready on return.
 *
 * All images are row-major. Dimensions and offsets count pixels.
 * The active region must fit inside the source. Samples outside the
 * active region are zero, even when the source image extends beyond it.
 * GraphNodeCanny uses _dst_w = _w and _dst_h = _h.
 *
 * @param req_id        Job ID retained for compatibility. No job is queued.
 * @param _input        Read-only uint8_t image, _src_h rows of _src_w pixels.
 * @param _magnitude    int16_t Sobel magnitudes, _dst_h rows of _dst_w elements.
 * @param _phase        uint8_t direction codes, same layout as _magnitude.
 *                      The DIRECTION_* constants are in ../kernels/canny.h.
 * @param _maxima       int16_t magnitudes after suppression, packed _w by _h.
 * @param _output       uint8_t edge map, packed _w by _h. Edges are 255,
 *                      all other pixels are 0.
 * @param _threshold_lo Inclusive lower threshold for weak edges.
 * @param _threshold_hi Inclusive threshold for strong edges. Both thresholds
 *                      use signed 16-bit magnitude units, with low <= high.
 * @param _w            Positive width of the active region.
 * @param _h            Positive height of the active region.
 * @param _src_w        Source width and row stride in bytes.
 * @param _src_h        Source height in rows.
 * @param _x_off        Zero-based left column of the active region.
 * @param _y_off        Zero-based top row of the active region.
 * @param _dst_w        Row stride of _magnitude and _phase in elements,
 *                      at least _w. Columns beyond _w are left unchanged.
 * @param _dst_h        Allocated rows of _magnitude and _phase, at least _h.
 *                      Rows beyond _h are left unchanged.
 */
extern void kernel_ref_canny_exe(
   unsigned int req_id,
   unsigned int _input,
   unsigned int _magnitude,
   unsigned int _phase,
   unsigned int _maxima,
   unsigned int _output,
   int _threshold_lo,
   int _threshold_hi,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h);

#ifdef __cplusplus
}
#endif
#endif
