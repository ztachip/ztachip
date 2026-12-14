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
 * @file nn_ref.h
 * @brief Synchronous CPU counterparts of the eight NN accelerator kernels.
 *
 * See the named functions in ../kernels and their PCORE workers in
 * conv.p, fcn.p and objdet.p. All addresses must fit in 32 bits.
 * The caller owns the buffers. The CPU accepts the original request
 * ID and returns synchronously on both PC and RISC-V.
 *
 * Pass the packed weights, split bias and SPU bundle produced by the layer's
 * Prepare() method. A bundle contains a 16-bit table count followed by
 * SPU_LOOKUP_SIZE signed 16-bit words per table. All feature tensors are
 * quantized unsigned bytes. Flat means [channel][row][column]. Interleaved
 * means [row][column][channel]. Dimensions are in elements.
 */
#ifndef ZTACHIP_NN_REF_H
#define ZTACHIP_NN_REF_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * See kernel_convolution_exe in ../kernels/conv.m.
 * Use flat _bot, with stride 1 and no padding for 1x1. The input side
 * is _botdim - 2*_pad. Select _top, _top_interleave or both via
 * _out_interleave. An unused output address may be zero.
 * Pass the graph's packed _coef, signed _biasHi and _biasLo, _stream
 * and _activation_scale. The CPU ignores the tile scheduling parameters.
 */
extern void kernel_ref_convolution_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   unsigned int _top_interleave,
   int _ksz,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   int _input_offset,
   int _activation_scale,
   unsigned int _stream,
   int _group,
   int _stride,
   int _pad,
   int _conv_dx,
   int _dycnt,
   int _groupsz,
   int _in_interleave,
   int _out_interleave
);

/**
 * See kernel_convolution_depthwise_exe in ../kernels/conv.m.
 * For depthwise 3x3, _in_interleave selects flat or interleaved _bot.
 * Pass the same prepared bias and SPU parameters as for convolution.
 * Set _out_interleave to kTensorFormatFlat and _top_interleave to zero.
 */
extern void kernel_ref_convolution_depthwise_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   unsigned int _top_interleave,
   int _ksz,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   int _input_offset,
   int _activation_scale,
   unsigned int _stream,
   int _group,
   int _stride,
   int _pad,
   int _conv_dx,
   int _dycnt,
   int _groupsz,
   int _in_interleave,
   int _out_interleave
);

/**
 * See kernel_innerProduct_exe in ../kernels/fcn.m.
 * Pass the packed GenFcWeight buffer and its original dimensions,
 * _num_pcore and _num_thread. _coefbotcnt counts input chunks and
 * _coeftopcnt includes padding. Only _topcnt output bytes are written.
 */
extern void kernel_ref_innerProduct_exe(
   unsigned int _req_id,
   unsigned int _coef,
   unsigned int _biasHi,
   unsigned int _biasLo,
   unsigned int _bot,
   unsigned int _top,
   int _topcnt,
   int _botcnt,
   int _coeftopcnt,
   int _coefbotcnt,
   unsigned int _stream,
   int _top_scale,
   int _num_pcore,
   int _num_thread
);

/**
 * See kernel_add_exe in ../kernels/conv.m.
 * Use the same layout for both inputs and the _size output bytes.
 */
extern void kernel_ref_add_exe(
   unsigned int _req_id,
   int _size,
   unsigned int _input_0,
   unsigned int _input_1,
   unsigned int _output,
   unsigned int _stream
);

/**
 * See kernel_Pooling_exe in ../kernels/fcn.m.
 * Supply one flat input plane per channel. Use _ksz == _botdim,
 * _topdim == 1 and _topcnt == _botcnt. The output has one byte per
 * channel. Pass the graph's _output_shift and _stream.
 */
extern void kernel_ref_Pooling_exe(
   unsigned int _req_id,
   unsigned int _bot,
   unsigned int _top,
   int _ksz,
   int _stride,
   int _topcnt,
   int _topdim,
   int _botcnt,
   int _botdim,
   unsigned int _stream,
   int _output_shift
);

/**
 * See kernel_concatenate_exe in ../kernels/fcn.m.
 * Each array has _cnt entries. The graph includes the offsets in
 * _dest[i]. Copy _copySize[i] bytes. A zero _spu[i] selects plain copy.
 */
extern void kernel_ref_concatenate_exe(
   unsigned int _req_id,
   int _cnt,
   unsigned int *_src,
   int *_copySize,
   unsigned int *_spu,
   unsigned int *_dest
);

/**
 * See kernel_logistic_exe in ../kernels/fcn.m.
 * Use _copySize bytes per buffer and the graph's two-table SPU bundle.
 */
extern void kernel_ref_logistic_exe(
   unsigned int _req_id,
   int _copySize,
   unsigned int _src,
   unsigned int _dest,
   unsigned int _spu
);

/**
 * See kernel_objdet_exe in ../kernels/objdet.m.
 * Pass _score[_numBoxes][_numClasses] in row order. Each of
 * _score_result and _class_result holds one byte per box.
 */
extern void kernel_ref_objdet_exe(
    unsigned int _req_id,
    unsigned int _score,
    unsigned int _score_result,
    unsigned int _class_result,
    int _numBoxes,
    int _numClasses
);

#ifdef __cplusplus
}
#endif
#endif
