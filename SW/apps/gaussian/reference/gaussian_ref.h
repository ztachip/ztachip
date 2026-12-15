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
 * @file gaussian_ref.h
 * @brief Planar Gaussian blur using the accelerator's Q10 coefficients.
 *
 * Synchronous reference for PC and RISC-V. See kernel_gaussian_exe in
 * ../kernels/gaussian.m and its workers in ../kernels/gaussian.p.
 * Use separate caller-owned buffers with native-width addresses.
 * Images are row-major. Dimensions and offsets count pixels.
 */
#ifndef ZTACHIP_GAUSSIAN_REF_H
#define ZTACHIP_GAUSSIAN_REF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Pass the graph's row-major 7x7 Q10 coefficients for comparison
 * with the accelerated kernel.
 *
 * The active region must fit in the source. Samples outside this region
 * contribute zero. Each destination plane starts with the filtered _w by
 * _h rectangle at (0,0). Any extra columns and rows are left unchanged.
 *
 * @param _req_id      Request ID retained for compatibility. No job is queued.
 * @param _input       Address of _nchannel unsigned byte planes.
 * @param _output      Address of _nchannel unsigned byte planes.
 * @param _kernel      Address of _ksz*_ksz signed 16-bit Q10 weights.
 * @param _nchannel    Number of source and destination planes.
 * @param _ksz         Use 7 on the accelerator. The CPU accepts odd sizes up to 7.
 * @param _w           Width of the active region.
 * @param _h           Height of the active region.
 * @param _src_w       Source row stride in bytes.
 * @param _src_h       Number of rows in each source plane.
 * @param _x_off       First source column.
 * @param _y_off       First source row.
 * @param _dst_w       Destination row stride in bytes, at least _w.
 * @param _dst_h       Rows per destination plane, at least _h.
 */
extern void kernel_ref_gaussian_exe(
   unsigned int _req_id,
   uintptr_t _input,
   uintptr_t _output,
   uintptr_t _kernel,
   int _nchannel,
   int _ksz,
   int _w,
   int _h,
   int _src_w,
   int _src_h,
   int _x_off,
   int _y_off,
   int _dst_w,
   int _dst_h
);

#ifdef __cplusplus
}
#endif
#endif
