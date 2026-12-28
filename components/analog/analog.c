#include "components/analog/internal.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/power/lock.h"
#include "ll_hpsys_cfg.h"
#include <stdatomic.h>

static atomic_flag busy = ATOMIC_FLAG_INIT;
/* The conversion timing derives from PCLK1. Owned by the holder of busy. */
static sf_clock_client_t clock = {.prepare = sf_clock_refuse};

sf_err_t sf_analog_acquire(sf_analog_guard_t *guard, sf_gate_t gate)
{
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    if (atomic_flag_test_and_set_explicit(&busy, memory_order_acquire)) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = sf_clock_attach(&clock);
    if (err != SF_OK) {
        atomic_flag_clear_explicit(&busy, memory_order_release);
        return err;
    }
    sf_power_acquire(); /* Until the conversion ends. */
    guard->power = 0;
    guard->gate = gate;
    sf_clock_enable(gate);
    return SF_OK;
}

void sf_analog_power(sf_analog_guard_t *guard, bool vbat)
{
    uint32_t needed = HPSYS_CFG_ANAU_CR_EN_BG | (vbat ? HPSYS_CFG_ANAU_CR_EN_VBAT_MON : 0);
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    guard->power = needed & ~READ_REG(hwp_hpsys_cfg->ANAU_CR);
    SET_BIT(hwp_hpsys_cfg->ANAU_CR, needed);
#ifdef SF32LB57X
    /* The DLLs share this bandgap, and one can start before the release. */
    guard->power &= ~HPSYS_CFG_ANAU_CR_EN_BG;
#endif
    __set_PRIMASK(mask);
}

void sf_analog_release(const sf_analog_guard_t *guard)
{
    if (guard->power) {
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        CLEAR_BIT(hwp_hpsys_cfg->ANAU_CR, guard->power);
        __set_PRIMASK(mask);
    }
    sf_clock_disable(guard->gate);
    sf_power_release();
    sf_clock_detach(&clock);
    atomic_flag_clear_explicit(&busy, memory_order_release);
}

uint32_t sf_analog_pclk_hz(void)
{
    return sf_clock_get_hz(SF_CLOCK_PCLK1);
}
