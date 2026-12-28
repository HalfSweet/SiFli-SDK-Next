#include "components/wdt/internal.h"

/* On SF32LB57 WDT1 belongs to the ACPU. HCPU supervision uses IWDT. */
const sf_wdt_controller_t sf_wdt_hcpu = {hwp_iwdt};

sf_err_t sf_wdt_hw_prepare(WDT_TypeDef *regs, uint32_t timeout)
{
    if (ll_wdt_is_active(regs) || ll_wdt_is_write_protected(regs)) {
        return SF_ERR_BUSY;
    }
    ll_wdt_set_response_mode(regs, LL_WDT_RESPONSE_RESET);
    ll_wdt_set_preint_count(regs, 0);
    ll_wdt_set_timeout1(regs, timeout);
    if (ll_wdt_get_timeout1(regs) != timeout || READ_BIT(regs->WDT_CR, WDT_WDT_CR_RESPONSE_MODE)) {
        return SF_ERR_IO;
    }
    return SF_OK;
}

/* Do not use SYNC_FG. Its clear is synchronized too and can hide the completion. */
static bool wait_done(WDT_TypeDef *regs, bool any, bool run)
{
    for (unsigned left = 50000; left; --left) {
        if (!ll_wdt_is_busy(regs) && (any || ll_wdt_is_active(regs) == run)) {
            return true;
        }
    }
    return false;
}

sf_err_t sf_wdt_hw_command(WDT_TypeDef *regs, bool run)
{
    if (ll_wdt_is_write_protected(regs)) {
        return SF_ERR_BUSY;
    }
    /* A command that follows another within a few clocks can overtake it. */
    if (!wait_done(regs, true, false)) {
        return SF_ERR_TIMEOUT;
    }
    if (run) {
        ll_wdt_feed(regs);
    } else {
        ll_wdt_disable(regs);
    }
    return wait_done(regs, false, run) ? SF_OK : SF_ERR_TIMEOUT;
}
