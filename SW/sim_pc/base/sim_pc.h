#ifndef ZTACHIP_SIM_PC_H
#define ZTACHIP_SIM_PC_H

// PC implementation of the clock and cache operations from src/soc.h.
// Memory, queue and download functions keep their existing declarations
// in base/ztalib.h and base/net.h. Include those APIs where they are used.
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Both counters wrap at 32 bits. Subtract unsigned samples to measure
// elapsed time across a wrap. TimeGet counts ms and Time2Get counts
// ticks at 120 MHz, independently of the host CPU frequency.
uint32_t TimeGet(void);
uint32_t Time2Get(void);

// Reference kernels and application code share the same address space.
void FLUSH_DATA_CACHE(void);

#ifdef __cplusplus
}
#endif
#endif // ZTACHIP_SIM_PC_H
