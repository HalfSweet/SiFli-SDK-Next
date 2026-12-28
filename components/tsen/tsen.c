#include "components/tsen/tsen.h"
#include "components/analog/internal.h"
#include "components/runtime/time.h"
#include "ll_tsen.h"

static sf_err_t measure(sf_analog_guard_t *guard, sf_tsen_sample_t *sample)
{
    TSEN_TypeDef *regs = hwp_tsen;
    uint32_t pclk = sf_analog_pclk_hz();
    /* TSEN accepts 1 or 2 MHz with a six-bit divider. */
    uint32_t target = pclk <= 63000000 ? 1000000 : 2000000;
    uint32_t divider = pclk / target;
    if (!divider || divider > 63 || pclk % target) {
        return SF_ERR_NOT_SUPPORTED;
    }
    uint32_t control = READ_REG(regs->TSEN_CTRL_REG);
    uint32_t interrupt = READ_BIT(regs->TSEN_IRQ, TSEN_TSEN_IRQ_TSEN_IMR);
    ll_tsen_disable_interrupt(regs);
    sf_analog_power(guard, false);
    ll_tsen_set_clock_div(regs, divider);
    ll_tsen_assert_reset(regs);
    ll_tsen_enable(regs);
    ll_tsen_power_up(regs);
    /* Allow at least 40 us before releasing reset and 20 us afterwards.
     * Two runtime ticks cover the initial fractional tick on an RTOS. */
    sf_sleep_ms(2);
    ll_tsen_release_reset(regs);
    sf_sleep_ms(2);
    ll_tsen_clear_interrupt(regs);
    ll_tsen_start(regs);
    sf_err_t err = SF_ERR_TIMEOUT;
    for (unsigned i = 0; i < 12; ++i) {
        sf_sleep_ms(1);
        if (ll_tsen_get_interrupt_raw(regs)) {
            int32_t raw = ll_tsen_read_data(regs);
            /* Nominal TSEN transfer, scaled before division to retain fractions. */
            sample->raw = raw;
            sample->millicelsius = ((raw + 3000) * 7490 + 50) / 101 - 277000;
            err = SF_OK;
            break;
        }
    }
    ll_tsen_stop(regs);
    ll_tsen_assert_reset(regs);
    ll_tsen_disable(regs);
    ll_tsen_power_down(regs);
    ll_tsen_clear_interrupt(regs);
    MODIFY_REG(regs->TSEN_IRQ, TSEN_TSEN_IRQ_TSEN_IMR, interrupt);
    WRITE_REG(regs->TSEN_CTRL_REG, control);
    return err;
}

sf_err_t sf_tsen_read(sf_tsen_sample_t *sample)
{
    if (!sample) {
        return SF_ERR_INVALID_ARG;
    }
    sf_analog_guard_t guard;
    sf_err_t err = sf_analog_acquire(&guard, SF_GATE_TSEN);
    if (err == SF_OK) {
        err = measure(&guard, sample);
        sf_analog_release(&guard);
    }
    return err;
}
