#ifndef SF_CLOCK_CHIP_H
#define SF_CLOCK_CHIP_H

#include "components/clock/hw.h"
#include "ll_rcc.h"

/* Where SF32LB52x and SF32LB57x differ. */
sf_err_t sf_clock_chip_check(void);
/* The bandgap that a DLL needs. */
void sf_clock_chip_power_dll(void);
/* Around a read of the factory trim from the eFuse. */
uint32_t sf_clock_chip_trim_begin(void);
void sf_clock_chip_trim_end(uint32_t saved);

/* At least us microseconds at any HCLK. */
void sf_clock_wait_us(uint32_t us);
/* dll is LL_RCC_DLL_INDEX_x with nothing running from it. hz is a multiple of 24 MHz. */
bool sf_clock_start_dll(uint32_t dll, uint32_t hz);

enum { SF_CLOCK_POLLS = 48000 };

#endif
