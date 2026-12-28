#ifndef SF_PULSE_H
#define SF_PULSE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t pin;
    uint32_t high_ms;
    uint32_t low_ms;
    uint32_t cycles;
    bool trace;
    bool rising_only;
} sf_pulse_t;

/* Blocking, application context only. Returns false on a binding or latch error. */
bool sf_pulse_run(const sf_pulse_t *pulse);

/* Emit one train on an output already opened by the application. */
bool sf_pulse_emit(const sf_pulse_t *pulse);

#ifdef __cplusplus
}
#endif

#endif
