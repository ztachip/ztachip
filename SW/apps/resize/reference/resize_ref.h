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
 * @file resize_ref.h
 * @brief Two-pass box resize with the original filter and SPU layout.
 *
 * Synchronous reference for PC and RISC-V. See kernel_resize_exe in
 * ../kernels/resize.m and its workers in ../kernels/resize.p.
 * Use separate caller-owned buffers whose addresses fit in 32 bits.
 * Images are row-major. Dimensions and offsets count pixels.
 */
#ifndef ZTACHIP_RESIZE_REF_H
#define ZTACHIP_RESIZE_REF_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The byte intermediate remains available in _temp after return.
 * Each axis uses a step of floor(16 * source size / destination size),
 * 16 rows of eight Q8 weights and 16 starting indices.
 *
 * For a direct call with GraphNodeResize parameters, pass the filter
 * addresses, index addresses, lengths and two-table SPU bundle unchanged.
 * To reproduce the private graph filters in a test, set both addresses
 * and length of an axis to zero. A zero _spu independently selects the
 * graph scaling tables. These defaults support downscaling up to 4 to 1.
 *
 * @param _req_id      Request ID retained for compatibility. No job is queued.
 * @param _input       Address of _nchannel*_src_h*_src_w source bytes.
 * @param _output      Address of _nchannel*_dst_h*_dst_w result bytes.
 * @param _temp        Address of _nchannel*_src_h*_dst_w intermediate bytes.
 * @param _filter_0    Horizontal coefficient address, or zero for defaults.
 * @param _filter_1    Vertical coefficient address, or zero for defaults.
 * @param _filteri_0   Horizontal index address, or zero for defaults.
 * @param _filteri_1   Vertical index address, or zero for defaults.
 * @param _filterLen_0 Horizontal tap count, or zero for defaults.
 * @param _filterLen_1 Vertical tap count, or zero for defaults.
 * @param _spu         Address of the ztaBuildSpuBundle result, or zero.
 *                      Table 0 scales columns and table 1 scales rows.
 * @param _nchannel    Number of independent image planes.
 * @param _src_w       Input width.
 * @param _src_h       Input height.
 * @param _dst_w       Output width.
 * @param _dst_h       Output height.
 * @param _scale_x     Input columns per horizontal group.
 * @param _scale_y     Input rows per vertical group.
 */
extern void kernel_ref_resize_exe(
   unsigned int _req_id,
   unsigned int _input,
   unsigned int _output,
   unsigned int _temp,
   unsigned int _filter_0,
   unsigned int _filter_1,
   unsigned int _filteri_0,
   unsigned int _filteri_1,
   int _filterLen_0,
   int _filterLen_1,
   unsigned int _spu,
   int _nchannel,
   int _src_w,
   int _src_h,
   int _dst_w,
   int _dst_h,
   int _scale_x,
   int _scale_y
);

#ifdef __cplusplus
}
#endif
#endif
