#ifndef SF_RUNTIME_TIME_H
#define SF_RUNTIME_TIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Application context only, 0..60000 ms. Tick-quantized, not a waveform timer. */
void sf_sleep_ms(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif
