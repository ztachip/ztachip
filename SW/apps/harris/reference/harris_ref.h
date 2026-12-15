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
 * @file harris_ref.h
 * @brief Harris corner scores and 3 by 3 non-maximum suppression.
 *
 * Synchronous reference for PC and RISC-V. See kernel_harris_exe in
 * ../kernels/harris.m and its workers in ../kernels/harris.p.
 * Use separate caller-owned buffers with native-width addresses.
 * Images are row-major. Dimensions and offsets count pixels.
 */
#ifndef ZTACHIP_HARRIS_REF_H
#define ZTACHIP_HARRIS_REF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Write the surviving corner scores to _output.
 *
 * The crop must fit in the source. Each pass reads zero beyond its active
 * rectangle. Only the gradient planes use the destination stride. Scores
 * and output are packed, with exactly _w samples per row. All intermediate
 * values remain available to the caller on return.
 *
 * @param _req_id      Request ID retained for compatibility. No job is queued.
 * @param _input       Address of the unsigned byte grayscale image.
 * @param _x_gradient  Address of the signed 16-bit horizontal gradient.
 * @param _y_gradient  Address of the signed 16-bit vertical gradient.
 * @param _score       Address of _w*_h int16_t scores before suppression.
 * @param _output      Address of _w*_h int16_t scores after suppression.
 * @param _w           Width of the active region.
 * @param _h           Height of the active region.
 * @param _src_w       Source row stride in bytes.
 * @param _src_h       Number of rows in each source plane.
 * @param _x_off       First source column.
 * @param _y_off       First source row.
 * @param _dst_w       Gradient row stride in int16_t elements, at least _w.
 * @param _dst_h       Allocated rows per gradient, at least _h.
 */
extern void kernel_ref_harris_exe(
   unsigned int _req_id,
   uintptr_t _input,
   uintptr_t _x_gradient,
   uintptr_t _y_gradient,
   uintptr_t _score,
   uintptr_t _output,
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
