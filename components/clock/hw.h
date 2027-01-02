#ifndef SF_CLOCK_HW_H
#define SF_CLOCK_HW_H

#include "components/clock/clock.h"
#include <stdbool.h>
#include <stddef.h>

/* What clock.c needs from the hardware. The host test supplies its own. */

/* One HCLK rate of a chip. The tables are in sf32lb52.c and sf32lb57.c. */
typedef enum { SF_CLOCK_HXT48, SF_CLOCK_DLL1 } sf_clock_source_t;
typedef enum { SF_CLOCK_S0, SF_CLOCK_S1 } sf_clock_supply_t;
typedef struct {
    uint32_t hclk_hz;
    uint8_t source;       /* sf_clock_source_t. DLL1 runs at hclk_hz * hdiv. */
    uint8_t hdiv;         /* SYSCLK / HCLK. */
    uint8_t pdiv1, pdiv2; /* PCLK = HCLK >> pdiv. PCLK1 is limited to 120 MHz. */
    uint8_t supply;       /* sf_clock_supply_t, the lowest that carries this rate. */
} sf_clock_point_t;

extern const sf_clock_point_t sf_clock_points[];
extern const size_t sf_clock_point_count;

uint32_t sf_clock_hw_mask(void);
void sf_clock_hw_unmask(uint32_t masked);
/* Interrupts masked. */
void sf_clock_hw_rates(sf_clock_rates_t *out);
/* SF_OK when HCLK can change at all in the present state (no side effects). */
sf_err_t sf_clock_hw_check(void);
/* True when the active clock source differs from next even at the same HCLK
 * (e.g. HRC48 -> HXT48 at 48 MHz on direct SRAM boot). */
bool sf_clock_hw_needs_switch(const sf_clock_point_t *next);
/* Ensure the crystal source is ready before switching or locking DLL1. Unmasked. */
sf_err_t sf_clock_hw_prepare_source(void);
/* Before a rise and after a fall of HCLK. Returns at once if it is set already. */
sf_err_t sf_clock_hw_supply(sf_clock_supply_t supply);
/* Lock DLL1 for this point while nothing uses it. Takes about 0.2 ms, so it stays
 * outside the masked part. */
sf_err_t sf_clock_hw_start(const sf_clock_point_t *point);
/* The source of this point runs. A running SysTick, the tick of every runtime, keeps
 * its period and phase. Interrupts masked. */
void sf_clock_hw_switch(const sf_clock_point_t *point, uint32_t old_hz);
/* 0 while DLL2/DLL3 is off. */
uint32_t sf_clock_hw_dll2_hz(void);
sf_err_t sf_clock_hw_dll2_start(uint32_t hz);
void sf_clock_hw_dll2_stop(void);
uint32_t sf_clock_hw_dll3_hz(void);
sf_err_t sf_clock_hw_dll3_start(uint32_t hz);
void sf_clock_hw_dll3_stop(void);

#endif
