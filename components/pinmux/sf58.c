#include "components/pinmux/sf56_58.h"

/* SiFli-SDK 32afb7f63, drivers/cmsis/sf32lb58x/{hpsys_pinmux,lpsys_pinmux,rtc}.h
 * and drivers/hal/bf0_hal_pinmux.c. PINMUX1 has SA00..19, SB00..19, PA00..93.
 * PINMUX2 has SC00..05, PB00..59. Both use direct four-bit function selectors. */
static const pin_layout_t layout = {
    .sip_bank_size = 20,
    .wake_pa = SF_PA64,
    .wake_pb = SF_PB54,
    .wake_count = 6,
    .rtc_pawkup = 0x5004b0ccu,
};

static bool is_mode_pad(sf_pad_t pad)
{
    return pad == SF_PA16 || pad == SF_PA17 || pad == SF_PA62 || pad == SF_PA63 || pad == SF_PA92 ||
           pad == SF_PA93 || pad == SF_PB00 || pad == SF_PB01 || pad == SF_PB28 || pad == SF_PB29 ||
           pad == SF_PB47 || pad == SF_PB48;
}

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg)
{
    bool mode = is_mode_pad(pad);
    if (!pin_supported(cfg, mode) || (route && (route->pinr || route->fsel > 15u))) {
        return SF_ERR_NOT_SUPPORTED;
    }
    uint32_t irq = pin_lock();
    pin_apply(&layout, pad, route, cfg, 15u, mode);
    pin_unlock(irq);
    return SF_OK;
}

sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out)
{
    return pin_save(&layout, pad, out);
}

sf_err_t sf_pin_hw_restore(sf_pad_t pad, const sf_pin_state_t *saved)
{
    uint32_t irq = pin_lock();
    pin_restore(&layout, pad, saved);
    pin_unlock(irq);
    return SF_OK;
}
