#include "components/wdt/internal.h"
#include "components/driver/port.h"
#include "components/cmsis/cm33.h"

struct sf_wdt {
    sf_driver_port_t port;
    WDT_TypeDef *regs;
    bool start_issued;
};

static struct sf_wdt unit;

sf_err_t sf_wdt_open(const sf_wdt_controller_t *controller, const sf_wdt_config_t *config,
                     sf_wdt_handle_t *out)
{
    if (controller != &sf_wdt_hcpu || !config || !out || !config->timeout_ticks ||
        config->timeout_ticks > WDT_WDT_CVR0_COUNT_VALUE_0) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_claim(&unit.port, 1);
    if (err != SF_OK) {
        return err;
    }
    /* A CPU reset leaves the watchdog of the previous run counting. */
    err = ll_wdt_is_active(controller->regs) ? sf_wdt_hw_command(controller->regs, false) : SF_OK;
    if (err == SF_OK) {
        err = sf_wdt_hw_prepare(controller->regs, config->timeout_ticks);
    }
    if (err != SF_OK) {
        sf_driver_port_release(&unit.port);
        return err;
    }
    unit.regs = controller->regs;
    unit.start_issued = false;
    *out = &unit;
    return SF_OK;
}

static sf_err_t lock(sf_wdt_handle_t watchdog)
{
    if (watchdog != &unit) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&unit.port, 0);
}

sf_err_t sf_wdt_start(sf_wdt_handle_t watchdog)
{
    sf_err_t err = lock(watchdog);
    if (err == SF_OK) {
        if (watchdog->start_issued) {
            err = SF_ERR_BUSY;
        } else {
            err = sf_wdt_hw_command(watchdog->regs, true);
            watchdog->start_issued = err == SF_OK || err == SF_ERR_TIMEOUT;
        }
        sf_driver_port_unlock(&watchdog->port);
    }
    return err;
}

sf_err_t sf_wdt_feed(sf_wdt_handle_t watchdog)
{
    sf_err_t err = lock(watchdog);
    if (err == SF_OK) {
        err = watchdog->start_issued && ll_wdt_is_active(watchdog->regs)
                  ? sf_wdt_hw_command(watchdog->regs, true)
                  : SF_ERR_INVALID_STATE;
        sf_driver_port_unlock(&watchdog->port);
    }
    return err;
}

sf_err_t sf_wdt_close(sf_wdt_handle_t watchdog)
{
    sf_err_t err = lock(watchdog);
    if (err == SF_OK) {
        if (watchdog->start_issued) {
            err = sf_wdt_hw_command(watchdog->regs, false);
        }
        sf_driver_port_unlock(&watchdog->port);
        if (err == SF_OK) {
            sf_driver_port_release(&watchdog->port);
        }
    }
    return err;
}
