#include "components/wdt/internal.h"

const sf_wdt_controller_t sf_wdt_hcpu = {hwp_wdt1};

sf_err_t sf_wdt_hw_prepare(WDT_TypeDef *regs, uint32_t timeout)
{
    if (ll_wdt_is_active(regs) || ll_wdt_is_write_protected(regs)) {
        return SF_ERR_BUSY;
    }
    ll_wdt_set_response_mode(regs, LL_WDT_RESPONSE_RESET);
    ll_wdt_set_timeout1(regs, timeout);
    if (ll_wdt_get_timeout1(regs) != timeout || READ_BIT(regs->WDT_CR, WDT_WDT_CR_RESPONSE_MODE)) {
        return SF_ERR_IO;
    }
    return SF_OK;
}

/* Without BUSY_FG a previous command gets about 1 ms, as in the vendor HAL. */
static void settle(WDT_TypeDef *regs)
{
    for (unsigned left = 20000; left; --left) {
        (void)READ_REG(regs->WDT_SR);
    }
}

sf_err_t sf_wdt_hw_command(WDT_TypeDef *regs, bool run)
{
    if (ll_wdt_is_write_protected(regs)) {
        return SF_ERR_BUSY;
    }
    if (run) {
        ll_wdt_feed(regs);
    } else {
        /* A stop within a few clocks of a feed can overtake it. */
        settle(regs);
        ll_wdt_disable(regs);
    }
    /* Do not use SYNC_FG. Its clear is synchronized too and can hide the completion. */
    for (unsigned left = 50000; left; --left) {
        if (ll_wdt_is_active(regs) == run) {
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}
