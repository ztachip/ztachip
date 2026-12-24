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

#ifndef _SOC_H_
#define _SOC_H_

// Compatibility header for existing applications and board-only drivers.
// Portable code includes hal/hal.h directly.
#include "../base/zta.h"
#include "../hal/hal.h"

#ifdef ZTA_SIM
#include "../sim_pc/base/sim_pc.h"
#elif !defined(ZTA_VERILATOR)
#include "../hal/fpga/registers.h"
// Preserve direct volatile reads in legacy timing-sensitive code (SD SPI).
#define TimeGet()  (APB[APB_TIME_GET])
#define Time2Get() (APB[APB_TIME2_GET])
#endif
#endif
