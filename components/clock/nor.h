#ifndef SF_CLOCK_NOR_H
#define SF_CLOCK_NOR_H

#include <stdbool.h>

/* Give the boot NOR its own clock, so that HCLK can change while code executes from
 * it. Only BL2 calls this, from SRAM. */
bool sf_clock_nor_start(void);
bool sf_clock_nor_ready(void);

#endif
