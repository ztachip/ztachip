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

#ifndef _APPS_NN_KERNELS_FCN_H_
#define _APPS_NN_KERNELS_FCN_H_
#ifdef __cplusplus
extern "C" {
#endif

#ifdef ZTA_SIM
#include "../reference/nn_ref.h"
#define kernel_innerProduct_exe kernel_ref_innerProduct_exe
#define kernel_concatenate_exe kernel_ref_concatenate_exe
#define kernel_logistic_exe kernel_ref_logistic_exe
#define kernel_Pooling_exe kernel_ref_Pooling_exe
#else
extern void kernel_innerProduct_exe(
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

extern void kernel_concatenate_exe(
   unsigned int _req_id,
   int _cnt,
   unsigned int *_src,
   int *_copySize,
   unsigned int *_spu,
   unsigned int *_dest
);

extern void kernel_logistic_exe(
   unsigned int _req_id,
   int _copySize,
   unsigned int _src,
   unsigned int _dest,
   unsigned int _spu
);

extern void kernel_Pooling_exe(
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
#endif

#define IP_CHUNK_SIZE  8

#define POOL_BOT_SIZE  8

#define CONCATENATE_BUFSZ 1600

#ifdef __cplusplus
}
#endif
#endif
