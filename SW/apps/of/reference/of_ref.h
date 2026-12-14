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
 * @file of_ref.h
 * @brief Dense Lucas-Kanade optical flow for two grayscale frames.
 *
 * Synchronous reference for PC and RISC-V. See kernel_of_exe in
 * ../kernels/of.m and its workers in ../kernels/of.p.
 * Use separate caller-owned buffers whose addresses fit in 32 bits.
 * Images are row-major. Dimensions and offsets count pixels.
 */
#ifndef ZTACHIP_OF_REF_H
#define ZTACHIP_OF_REF_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Both source crops must fit. The CPU pads outside the active region with zero.
 *
 * The gradient planes use _dst_w as their stride. Both vector planes and
 * all three optional display planes are packed with _w samples per row.
 * The display contains positive X, negative X magnitude and absolute Y,
 * in that order, with each default channel limited to 255.
 *
 * Pass the SPU bundle built by GraphNodeOpticalFlow, or zero to
 * construct the same tables locally.
 *
 * @param req_id       Request ID retained for compatibility. No job is queued.
 * @param _input       Array of two byte-image addresses. Element 0 is the current
 *                      frame and element 1 is the previous frame.
 * @param _x_gradient  Address of the signed 16-bit X derivative.
 * @param _y_gradient  Address of the signed 16-bit Y derivative.
 * @param _t_gradient  Address of the signed 16-bit temporal derivative.
 * @param _x_vect      Address of _w*_h int16_t horizontal flow values.
 * @param _y_vect      Address of _w*_h int16_t vertical flow values.
 * @param _display     Address of 3*_w*_h display bytes, or zero to skip.
 * @param _spu         Address of the SPU bundle, or zero for the graph defaults.
 * @param _w           Width of the active region.
 * @param _h           Height of the active region.
 * @param _src_w       Source row stride in bytes.
 * @param _src_h       Number of rows in each source plane.
 * @param _x_off       First source column.
 * @param _y_off       First source row.
 * @param _dst_w       Gradient row stride in int16_t elements, at least _w.
 * @param _dst_h       Allocated rows per gradient, at least _h.
 */
extern void kernel_ref_of_exe(
   unsigned int req_id,
   unsigned int _input[2],
   unsigned int _x_gradient,
   unsigned int _y_gradient,
   unsigned int _t_gradient,
   unsigned int _x_vect,
   unsigned int _y_vect,
   unsigned int _display,
   unsigned int _spu,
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
