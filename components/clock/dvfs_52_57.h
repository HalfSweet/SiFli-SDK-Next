#ifndef SF_CLOCK_DVFS_52_57_H
#define SF_CLOCK_DVFS_52_57_H

#include <stdint.h>

/* Around a read of the factory trim from the eFuse (SF32LB52x and SF32LB57x). */
uint32_t sf_clock_chip_trim_begin(void);
void sf_clock_chip_trim_end(uint32_t saved);

#endif
