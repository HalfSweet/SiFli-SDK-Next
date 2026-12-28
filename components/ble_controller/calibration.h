#pragma once

#include "components/clock/clock.h"
#include <stdbool.h>
#include <stdint.h>

bool sf57_rf_calibrate(void);

/* DWT cycles per microsecond at the running HCLK. */
#define SF57_CYCLES_US (sf_clock_get_hz(SF_CLOCK_HCLK) / 1000000u)
