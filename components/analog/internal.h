#ifndef SF_ANALOG_INTERNAL_H
#define SF_ANALOG_INTERNAL_H

#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/driver/error.h"
#include <stdbool.h>

/* GPADC shares HPSYS_CFG.ANAU_CR with the TSEN of SF32LB52 and the radio
 * calibration of SF32LB57. Serialize individual conversions and return only the
 * bias bits acquired by this caller. The bandgap of SF32LB57 stays on. */
typedef struct {
    sf_gate_t gate;
    uint32_t power;
} sf_analog_guard_t;

sf_err_t sf_analog_acquire(sf_analog_guard_t *guard, sf_gate_t gate);
void sf_analog_power(sf_analog_guard_t *guard, bool vbat);
void sf_analog_release(const sf_analog_guard_t *guard);
uint32_t sf_analog_pclk_hz(void);

#endif
