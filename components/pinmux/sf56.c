#include "components/pinmux/sf56_58.h"

/* SiFli-SDK 32afb7f63, drivers/cmsis/sf32lb56x/{rtc,pmuc,hpsys_cfg,lpsys_cfg}.h
 * and drivers/hal/bf0_hal_pinmux.c. PINMUX1 has SA00..12, SB00..12, PA00..78.
 * PINMUX2 has SC00..05, PB00..36 and a three-bit FSEL. */
static const pin_layout_t layout = {
    .sip_bank_size = 13,
    .wake_pa = SF_PA50,
    .wake_pb = SF_PB32,
    .wake_count = 5,
    .rtc_pawkup = 0x5004b0c4u,
};

static bool is_mode_pad(sf_pad_t pad)
{
    return pad == SF_PA17 || pad == SF_PA18 || pad == SF_PA48 || pad == SF_PA49 || pad == SF_PB00 ||
           pad == SF_PB01 || pad == SF_PB23 || pad == SF_PB24;
}

static bool xtal_in_use(sf_pad_t pad)
{
    /* PMUC.LXT_CR.EN reserves PA55 and PA56 for the 32 kHz crystal. */
    const volatile uint32_t *lxt_cr = (const volatile uint32_t *)0x5004a01cu;
    return (pad == SF_PA55 || pad == SF_PA56) && (*lxt_cr & 1u);
}

static void select_pinr(sf_pad_t pad, const sf_pin_route_t *route)
{
    /* The generated route restricts each signal to PA or PB according to its owner.
     * PINR stores the local GPIO number, without either bank's SiP pad prefix. */
    bool lp = pin_lpsys(pad);
    uintptr_t base = lp ? 0x5000f000u : 0x4000b000u;
    volatile uint32_t *reg = (volatile uint32_t *)(base + route->pinr);
    uint32_t number = pad - (lp ? SF_PB00 : SF_PA00);
    uint32_t mask = ((1u << route->width) - 1u) << route->shift;
    *reg = (*reg & ~mask) | ((number << route->shift) & mask);
}

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg)
{
    bool mode = is_mode_pad(pad);
    uint32_t fsel_mask = pin_lpsys(pad) ? 7u : 15u;
    if (!pin_supported(cfg, mode) || (route && route->fsel > fsel_mask)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    uint32_t irq = pin_lock();
    if (xtal_in_use(pad)) {
        pin_unlock(irq);
        return SF_ERR_BUSY;
    }
    if (route && route->pinr) {
        select_pinr(pad, route);
    }
    pin_apply(&layout, pad, route, cfg, fsel_mask, mode);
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
    if (xtal_in_use(pad)) {
        pin_unlock(irq);
        return SF_ERR_BUSY;
    }
    pin_restore(&layout, pad, saved);
    pin_unlock(irq);
    return SF_OK;
}
