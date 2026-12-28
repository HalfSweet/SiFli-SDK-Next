#ifndef SF_CLOCK_PRESCALER_H
#define SF_CLOCK_PRESCALER_H

#include <stdint.h>

/* The divider for a 16-bit timer prescaler, 1..65536. 0 when no exact one exists. */
static inline uint32_t sf_prescaler_exact(uint32_t input_hz, uint32_t tick_hz)
{
    const uint32_t divider = input_hz / tick_hz;
    return input_hz % tick_hz || divider > 65536u ? 0 : divider;
}

/* The closest one, for the time that a change of HCLK spends on the crystal. */
static inline uint32_t sf_prescaler_nearest(uint32_t input_hz, uint32_t tick_hz)
{
    const uint32_t divider = (uint32_t)(((uint64_t)input_hz + tick_hz / 2) / tick_hz);
    return !divider ? 1 : divider > 65536u ? 65536u : divider;
}

#endif
