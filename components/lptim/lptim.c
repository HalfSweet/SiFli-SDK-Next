#include "components/lptim/lptim.h"
#include "components/clock/clock.h"
#include "components/driver/port.h"
#include "components/power/lock.h"
#include "ll_lptim.h"

struct sf_lptim_controller {
    LPTIM_TypeDef *regs;
    IRQn_Type irq;
    uint8_t index;
};

struct sf_lptim {
    sf_driver_port_t port;
    const sf_lptim_controller_t *controller;
    sf_lptim_config_t config;
    volatile bool running;
    sf_clock_client_t clock;
};

const sf_lptim_controller_t sf_lptim1 = {hwp_lptim1, LPTIM1_IRQn, 0};
#ifndef SF32LB58X
const sf_lptim_controller_t sf_lptim2 = {hwp_lptim2, LPTIM2_IRQn, 1};
static struct sf_lptim timers[2];
#else
static struct sf_lptim timers[1];
#endif

sf_err_t sf_lptim_open(const sf_lptim_controller_t *hw, const sf_lptim_config_t *config,
                       sf_lptim_handle_t *out)
{
#ifndef SF32LB58X
    const bool valid_hw = hw == &sf_lptim1 || hw == &sf_lptim2;
#else
    const bool valid_hw = hw == &sf_lptim1;
#endif
    if (!valid_hw || !config || !out ||
        (config->clock != SF_LPTIM_LPCLK && config->clock != SF_LPTIM_PCLK2) || !config->divider ||
        config->divider > 128 || (config->divider & (config->divider - 1)) || !config->reload ||
        config->reload > LPTIM_ARR_ARR) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_lptim_handle_t timer = &timers[hw->index];
    sf_err_t err = sf_driver_port_claim(&timer->port, hw->index + 1);
    if (err != SF_OK) {
        return err;
    }
    LPTIM_TypeDef *regs = hw->regs;
    if (regs->CR || regs->IER || NVIC_GetEnableIRQ(hw->irq)) {
        sf_driver_port_release(&timer->port);
        return SF_ERR_BUSY;
    }
    if (config->clock == SF_LPTIM_PCLK2) {
        /* The divider is the caller's choice, so it cannot follow a change. */
        timer->clock = (sf_clock_client_t){.prepare = sf_clock_refuse};
        err = sf_clock_attach(&timer->clock);
        if (err != SF_OK) {
            sf_driver_port_release(&timer->port);
            return err;
        }
        sf_power_acquire(); /* LPCLK keeps running in light sleep, PCLK2 does not. */
    }
    timer->controller = hw;
    timer->config = *config;
    timer->running = false;
    /* Software trigger, internal clock, no output or wakeup configuration. */
    WRITE_REG(regs->CFGR, 0);
    ll_lptim_set_clock_source(regs, config->clock == SF_LPTIM_LPCLK ? LL_LPTIM_CLK_SRC_LPCLK
                                                                    : LL_LPTIM_CLK_SRC_PCLK2);
    ll_lptim_set_prescaler(regs, __builtin_ctz(config->divider));
    *out = timer;
    return SF_OK;
}

static sf_err_t lock(sf_lptim_handle_t timer)
{
#ifndef SF32LB58X
    if (timer != &timers[0] && timer != &timers[1]) {
        return SF_ERR_INVALID_ARG;
    }
#else
    if (timer != &timers[0]) {
        return SF_ERR_INVALID_ARG;
    }
#endif
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&timer->port, 0);
}

static bool reset_complete(LPTIM_TypeDef *regs)
{
    for (unsigned i = 0; i < 65536; ++i) {
        if (!(regs->CR & LPTIM_CR_COUNTRST)) {
            return true;
        }
    }
    return false;
}

static sf_err_t start(sf_lptim_handle_t timer)
{
    if (timer->running) {
        return SF_ERR_BUSY;
    }
    const sf_lptim_controller_t *hw = timer->controller;
    LPTIM_TypeDef *regs = hw->regs;
    ll_lptim_reset_counter(regs);
    if (!reset_complete(regs)) {
        return SF_ERR_TIMEOUT;
    }
    ll_lptim_enable(regs);
    ll_lptim_set_repetition(regs, 0);
    ll_lptim_set_compare(regs, 0);
    ll_lptim_set_auto_reload(regs, timer->config.reload);
    ll_lptim_clear_auto_reload_flag(regs);
    timer->running = true;
    if (timer->config.on_overflow) {
        NVIC_ClearPendingIRQ(hw->irq);
        NVIC_SetPriority(hw->irq, 5);
        ll_lptim_enable_auto_reload_interrupt(regs);
        NVIC_EnableIRQ(hw->irq);
    }
    if (timer->config.one_shot) {
        ll_lptim_start_single(regs);
    } else {
        ll_lptim_start_continuous(regs);
    }
    return SF_OK;
}

sf_err_t sf_lptim_start(sf_lptim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        err = start(timer);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

static void stop(sf_lptim_handle_t timer)
{
    const sf_lptim_controller_t *hw = timer->controller;
    if (timer->config.on_overflow) {
        NVIC_DisableIRQ(hw->irq);
        ll_lptim_disable_auto_reload_interrupt(hw->regs);
        NVIC_ClearPendingIRQ(hw->irq);
    }
    ll_lptim_disable(hw->regs);
    ll_lptim_clear_auto_reload_flag(hw->regs);
    timer->running = false;
}

sf_err_t sf_lptim_stop(sf_lptim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        if (reset_complete(timer->controller->regs)) {
            stop(timer);
        } else {
            err = SF_ERR_TIMEOUT;
        }
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_lptim_count(sf_lptim_handle_t timer, uint32_t *ticks)
{
    if (!ticks) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err != SF_OK) {
        return err;
    }
    LPTIM_TypeDef *regs = timer->controller->regs;
    uint32_t sample = ll_lptim_get_counter(regs);
    if (timer->config.clock == SF_LPTIM_LPCLK) {
        err = SF_ERR_TIMEOUT;
        for (unsigned i = 0; i < 32; ++i) {
            uint32_t previous = sample;
            sample = ll_lptim_get_counter(regs);
            if (sample == previous) {
                err = SF_OK;
                break;
            }
        }
    }
    if (err == SF_OK) {
        *ticks = sample;
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}

static bool consume(sf_lptim_handle_t timer)
{
    LPTIM_TypeDef *regs = timer->controller->regs;
    if (!timer->running || !ll_lptim_get_auto_reload_flag(regs)) {
        return false;
    }
    if (timer->config.one_shot) {
        stop(timer);
    } else {
        ll_lptim_clear_auto_reload_flag(regs);
    }
    return true;
}

sf_err_t sf_lptim_elapsed(sf_lptim_handle_t timer, bool *elapsed)
{
    if (!elapsed) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        if (timer->config.on_overflow) {
            err = SF_ERR_INVALID_STATE;
        } else {
            *elapsed = consume(timer);
        }
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_lptim_close(sf_lptim_handle_t timer)
{
    sf_err_t err = sf_lptim_stop(timer);
    if (err == SF_OK) {
        if (timer->config.clock == SF_LPTIM_PCLK2) {
            sf_clock_detach(&timer->clock);
            sf_power_release();
        }
        sf_driver_port_release(&timer->port);
    }
    return err;
}

static void overflow(sf_lptim_handle_t timer)
{
    if (timer->config.on_overflow && consume(timer)) {
        timer->config.on_overflow(timer, timer->config.user);
    }
}

void LPTIM1_IRQHandler(void)
{
    overflow(&timers[0]);
}

#ifndef SF32LB58X
void LPTIM2_IRQHandler(void)
{
    overflow(&timers[1]);
}
#endif
