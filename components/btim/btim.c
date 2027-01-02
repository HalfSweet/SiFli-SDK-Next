#include "components/btim/btim.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/clock/prescaler.h"
#include "components/power/lock.h"
#include "components/driver/port.h"
#include "ll_btim.h"
#include <stddef.h>

struct sf_btim_controller {
    BTIM_TypeDef *regs;
    IRQn_Type irq;
    sf_gate_t gate;
    uint8_t index;
};

struct sf_btim {
    sf_driver_port_t port;
    const sf_btim_controller_t *controller;
    void (*on_update)(sf_btim_handle_t timer, void *user);
    void *user;
    uint32_t tick_hz;
    bool one_shot;
    bool armed;
    sf_clock_client_t clock;
};

const sf_btim_controller_t sf_btim1 = {hwp_btim1, BTIM1_IRQn, SF_GATE_BTIM1, 0};
const sf_btim_controller_t sf_btim2 = {hwp_btim2, BTIM2_IRQn, SF_GATE_BTIM2, 1};
static struct sf_btim timers[2];

static bool follows_pclk1(const sf_btim_controller_t *hw)
{
#if defined(SF32LB58X)
    (void)hw;
    return true;
#else
    return hw == &sf_btim1;
#endif
}

static uint32_t input_hz(const sf_btim_controller_t *hw)
{
    if (follows_pclk1(hw)) {
        return sf_clock_get_hz(SF_CLOCK_PCLK1);
    }
#if defined(SF32LB52X)
    return 24000000u;
#else
    return 48000000u;
#endif
}

static sf_err_t clock_prepare(void *user, const sf_clock_rates_t *next)
{
    sf_btim_handle_t timer = user;
    sf_err_t err = sf_driver_port_lock(&timer->port, 0);
    if (err == SF_OK && !sf_prescaler_exact(next->pclk1_hz, timer->tick_hz)) {
        sf_driver_port_unlock(&timer->port);
        err = SF_ERR_NOT_SUPPORTED;
    }
    return err;
}

/* The prescaler loads at the next period unless software forces an update, which
 * also clears the count. Put the count back, so that the period keeps its length. */
static void clock_apply(void *user, const sf_clock_rates_t *now)
{
    sf_btim_handle_t timer = user;
    BTIM_TypeDef *regs = timer->controller->regs;
    const uint32_t cr1 = regs->CR1;
    WRITE_REG(regs->CR1, cr1 & ~BTIM_CR1_CEN);
    const uint32_t count = ll_btim_get_counter(regs);
    ll_btim_set_prescaler(regs, sf_prescaler_nearest(now->pclk1_hz, timer->tick_hz) - 1);
    ll_btim_generate_update(regs);
    WRITE_REG(regs->CNT, count);
    /* A one-shot that ended meanwhile stays stopped. */
    if (!timer->one_shot || !ll_btim_get_update_flag(regs)) {
        WRITE_REG(regs->CR1, cr1);
    }
}

static void clock_finish(void *user)
{
    sf_driver_port_unlock(&((sf_btim_handle_t)user)->port);
}

/* Also unlocks. */
static void release(sf_btim_handle_t timer)
{
    if (follows_pclk1(timer->controller)) {
        sf_clock_detach(&timer->clock);
    }
    sf_driver_port_unlock(&timer->port);
    sf_driver_port_release(&timer->port);
}

sf_err_t sf_btim_open(const sf_btim_controller_t *hw, const sf_btim_config_t *config,
                      sf_btim_handle_t *out)
{
    /* ARR = period_ticks - 1. A zero reload blocks the BTIM counter. */
    if ((hw != &sf_btim1 && hw != &sf_btim2) || !config || !out || !config->tick_hz ||
        config->period_ticks < 2 || config->period_ticks > (1ULL << 32)) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_btim_handle_t timer = &timers[hw->index];
    sf_err_t err = sf_driver_port_claim(&timer->port, hw->index + 1);
    if (err != SF_OK) {
        return err;
    }
    /* The lock keeps the input clock from changing until the registers match it. */
    timer->clock = (sf_clock_client_t){clock_prepare, clock_apply, clock_finish, timer, NULL};
    err = sf_driver_port_lock(&timer->port, 0);
    if (err == SF_OK && follows_pclk1(hw) && (err = sf_clock_attach(&timer->clock)) != SF_OK) {
        sf_driver_port_unlock(&timer->port);
    }
    if (err != SF_OK) {
        sf_driver_port_release(&timer->port);
        return err;
    }
    timer->controller = hw;
    timer->tick_hz = config->tick_hz;
    timer->one_shot = config->one_shot;
    const uint32_t divider = sf_prescaler_exact(input_hz(hw), config->tick_hz);
    if (!divider) {
        release(timer);
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_clock_enable(hw->gate);
    sf_clock_reset(hw->gate);
    BTIM_TypeDef *regs = hw->regs;
    timer->on_update = config->on_update;
    timer->user = config->user;
    timer->armed = false;
    WRITE_REG(regs->CR1, BTIM_CR1_URS | BTIM_CR1_ARPE | (config->one_shot ? BTIM_CR1_OPM : 0));
    ll_btim_set_prescaler(regs, divider - 1);
    ll_btim_set_auto_reload(regs, config->period_ticks - 1);
    ll_btim_generate_update(regs);
    ll_btim_clear_update_flag(regs);
    sf_power_acquire();
    sf_driver_port_unlock(&timer->port);
    *out = timer;
    return SF_OK;
}

static sf_err_t lock(sf_btim_handle_t timer)
{
    if (timer != &timers[0] && timer != &timers[1]) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&timer->port, 0);
}

sf_err_t sf_btim_start(sf_btim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err != SF_OK) {
        return err;
    }
    const sf_btim_controller_t *hw = timer->controller;
    /* One-shot completion clears CEN before the event is consumed. */
    if (ll_btim_is_enabled(hw->regs) || ll_btim_get_update_flag(hw->regs)) {
        sf_driver_port_unlock(&timer->port);
        return SF_ERR_BUSY;
    }
    ll_btim_generate_update(hw->regs);
    ll_btim_clear_update_flag(hw->regs);
    if (timer->on_update) {
        timer->armed = true;
        NVIC_ClearPendingIRQ(hw->irq);
        NVIC_SetPriority(hw->irq, 5);
        ll_btim_enable_update_interrupt(hw->regs);
        NVIC_EnableIRQ(hw->irq);
    }
    ll_btim_enable(hw->regs);
    sf_driver_port_unlock(&timer->port);
    return SF_OK;
}

static void stop(sf_btim_handle_t timer)
{
    const sf_btim_controller_t *hw = timer->controller;
    if (timer->armed) {
        NVIC_DisableIRQ(hw->irq);
        ll_btim_disable_update_interrupt(hw->regs);
        timer->armed = false;
        NVIC_ClearPendingIRQ(hw->irq);
    }
    ll_btim_disable(hw->regs);
    ll_btim_clear_update_flag(hw->regs);
}

sf_err_t sf_btim_stop(sf_btim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_btim_count(sf_btim_handle_t timer, uint32_t *ticks)
{
    if (!ticks) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        *ticks = ll_btim_get_counter(timer->controller->regs);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_btim_elapsed(sf_btim_handle_t timer, bool *elapsed)
{
    if (!elapsed) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        if (timer->on_update) {
            err = SF_ERR_INVALID_STATE;
        } else {
            BTIM_TypeDef *regs = timer->controller->regs;
            *elapsed = ll_btim_get_update_flag(regs);
            if (*elapsed) {
                ll_btim_clear_update_flag(regs);
            }
        }
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_btim_close(sf_btim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_clock_disable(timer->controller->gate);
        release(timer);
        sf_power_release();
    }
    return err;
}

static void update(sf_btim_handle_t timer)
{
    if (timer->armed && ll_btim_get_update_flag(timer->controller->regs)) {
        ll_btim_clear_update_flag(timer->controller->regs);
        timer->on_update(timer, timer->user);
    }
}

void BTIM1_IRQHandler(void)
{
    update(&timers[0]);
}

void BTIM2_IRQHandler(void)
{
    update(&timers[1]);
}
