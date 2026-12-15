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

#ifndef ZTACHIP_EQUALIZE_REF_H
#define ZTACHIP_EQUALIZE_REF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void kernel_ref_equalize_exe(unsigned int req, uintptr_t input, uintptr_t histogram,
                         uintptr_t output, int channels, uintptr_t table, int w, int h);

#ifdef __cplusplus
}
#endif
#endif
