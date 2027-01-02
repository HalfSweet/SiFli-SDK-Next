#ifndef SF_CLOCK_CHIP_H
#define SF_CLOCK_CHIP_H

#include "components/clock/hw.h"
#include "ll_rcc.h"

/* Chip-specific hooks supplied by sf32lb52.c, sf32lb57.c, or sf32lb58.c. */
/* Pure read-only validation before any clock change (no hardware side effects). */
sf_err_t sf_clock_chip_check(void);
/* Ensure HXT48 is running (checked on 52/57, started on demand on 58). */
sf_err_t sf_clock_chip_ensure_hxt48(void);
/* Supply readiness for HCLK scaling (DVFS trim/rail check on 52/57, fixed rail on 58). */
sf_err_t sf_clock_chip_supply_ready(void);
/* Whether the active rail permits starting DLL2. */
bool sf_clock_chip_dll2_ready(void);
/* The bandgap that a DLL needs. */
void sf_clock_chip_power_dll(void);

/* At least us microseconds at any HCLK. */
void sf_clock_wait_us(uint32_t us);
/* dll is LL_RCC_DLL_INDEX_x with nothing running from it. hz is a multiple of 24 MHz. */
bool sf_clock_start_dll(uint32_t dll, uint32_t hz);

enum { SF_CLOCK_POLLS = 48000 };

#endif
