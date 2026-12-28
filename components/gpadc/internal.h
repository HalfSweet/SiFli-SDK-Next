#ifndef SF_GPADC_INTERNAL_H
#define SF_GPADC_INTERNAL_H
#include "components/gpadc/gpadc.h"
#include "ll_gpadc.h"
#include <stdbool.h>

struct sf_gpadc_controller {
    unsigned slots;
};

sf_err_t sf_gpadc_hw_timing(ll_gpadc_clock_config_t *clock);
uint32_t sf_gpadc_hw_enable(sf_gpadc_supply_t supply);
void sf_gpadc_hw_restore(uint32_t saved);
#endif
