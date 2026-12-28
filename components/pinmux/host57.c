/* Host-only pad storage for SF32LB57-LCD BSP tests. */
#include "components/pinmux/pad.h"

static uint32_t pads[SF_SB12 + 1];

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg)
{
    pads[pad] = pin_update(pads[pad], route, cfg, 0xff, 8, false);
    return SF_OK;
}

sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out)
{
    out->value = pads[pad];
    out->wake = 0;
    return SF_OK;
}

sf_err_t sf_pin_hw_restore(sf_pad_t pad, const sf_pin_state_t *saved)
{
    pads[pad] = saved->value;
    return SF_OK;
}
