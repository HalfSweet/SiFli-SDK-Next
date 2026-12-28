#ifndef SF_PINMUX_INTERNAL_H
#define SF_PINMUX_INTERNAL_H

#include "components/pinmux/pinmux.h"

typedef struct {
    uint8_t fsel, pinr, shift, width;
} sf_pin_route_t;

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg);
sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out);
sf_err_t sf_pin_hw_restore(sf_pad_t pad, const sf_pin_state_t *saved);

#endif
