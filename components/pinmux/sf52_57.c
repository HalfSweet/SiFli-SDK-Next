#include "components/clock/gate.h"
#include "components/pinmux/pad.h"

#include "ll_pinmux.h"

static volatile uint32_t *pad_register(sf_pad_t pad)
{
    sf_clock_enable(SF_GATE_PINMUX1);
    unsigned index = offsetof(HPSYS_PINMUX_TypeDef, PAD_PA00) / sizeof(uint32_t) + pad - SF_PA00;
    if (pad >= SF_SA00) {
        index = pad - SF_SA00;
    }
#ifdef SF32LB57X
    if (pad >= SF_SB00) {
        index = offsetof(HPSYS_PINMUX_TypeDef, PAD_SB00) / sizeof(uint32_t) + pad - SF_SB00;
    }
#endif
    return ll_pinmux_get_pad_reg(hwp_pinmux1, index);
}

#ifdef SF32LB52X
/* PA24..27 use the RTC backup pads. AON_PA28..33 are disconnected on 52.
 * Store only this pad's two pull bits to preserve concurrent changes elsewhere. */
static uint32_t wake_pull(sf_pad_t pad, bool write, uint32_t bits)
{
    if (pad >= SF_PA24 && pad <= SF_PA27) {
        uintptr_t base = (uintptr_t)&hwp_rtc->PBR0R;
        volatile uint32_t *reg = (volatile uint32_t *)(base + (pad - SF_PA24) * sizeof(uint32_t));
        if (write) {
            MODIFY_REG(*reg, RTC_PBR0R_PE | RTC_PBR0R_PS, (bits & 3u) << RTC_PBR0R_PE_Pos);
            return 0;
        }
        return (*reg >> RTC_PBR0R_PE_Pos) & 3u;
    }
    if (pad >= SF_PA34 && pad <= SF_PA44) {
        uint32_t mask = 1u << (pad - SF_PA28);
        if (write) {
            MODIFY_REG(hwp_rtc->PAWK2R, mask, (bits & 2u) ? mask : 0u);
            MODIFY_REG(hwp_rtc->PAWK1R, mask, (bits & 1u) ? mask : 0u);
            return 0;
        }
        return ((hwp_rtc->PAWK1R & mask) ? 1u : 0u) | ((hwp_rtc->PAWK2R & mask) ? 2u : 0u);
    }
    return 0;
}
#endif

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg)
{
    bool mode = false;
#ifdef SF32LB52X
    mode = pad >= SF_PA39 && pad <= SF_PA42;
    if (route && route->fsel > HPSYS_PINMUX_PAD_PA00_FSEL_Msk) {
        return SF_ERR_INVALID_ARG;
    }
    if (route && route->pinr &&
        (route->pinr < offsetof(HPSYS_CFG_TypeDef, I2C1_PINR) ||
         route->pinr > offsetof(HPSYS_CFG_TypeDef, ATIM1_PINR3) || pad > SF_PA44)) {
        return SF_ERR_INVALID_ARG;
    }
#endif
    if (!pin_supported(cfg, mode)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    volatile uint32_t *reg = pad_register(pad);
    uint32_t value = pin_update(*reg, route, cfg, HPSYS_PINMUX_PAD_PA00_FSEL_Msk,
                                HPSYS_PINMUX_PAD_PA00_PE_Pos, mode);
#ifdef SF32LB52X
    if (route && route->pinr) {
        volatile uint32_t *pinr = (volatile uint32_t *)(HPSYS_CFG_BASE + route->pinr);
        uint32_t mask = ((1u << route->width) - 1u) << route->shift;
        MODIFY_REG(*pinr, mask, (pad - SF_PA00) << route->shift);
    }
    if (cfg->pull != SF_PULL_KEEP) {
        wake_pull(pad, true, value >> HPSYS_PINMUX_PAD_PA00_PE_Pos);
    }
#endif
    *reg = value;
    __set_PRIMASK(irq);
    return SF_OK;
}

sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out)
{
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    out->value = *pad_register(pad);
#ifdef SF32LB52X
    out->wake = wake_pull(pad, false, 0);
#else
    out->wake = 0;
#endif
    __set_PRIMASK(irq);
    return SF_OK;
}

sf_err_t sf_pin_hw_restore(sf_pad_t pad, const sf_pin_state_t *saved)
{
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    volatile uint32_t *reg = pad_register(pad);
#ifdef SF32LB52X
    wake_pull(pad, true, saved->wake);
#endif
    *reg = saved->value;
    __set_PRIMASK(irq);
    return SF_OK;
}
