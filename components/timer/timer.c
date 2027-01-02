#include "components/timer/internal.h"
#include "components/clock/prescaler.h"
#include "components/power/lock.h"
#include <stddef.h>

static sf_timer_handle_t owners[2];

/* An encoder counts edges and has no tick rate. */
static bool counts_time(sf_timer_handle_t timer)
{
    return !READ_BIT(timer->controller->regs->SMCR, GPT_SMCR_SMS);
}

static sf_err_t clock_prepare(void *user, const sf_clock_rates_t *next)
{
    sf_timer_handle_t timer = user;
    sf_err_t err = sf_driver_port_lock(&timer->port, 0);
    if (err == SF_OK && counts_time(timer) &&
        !sf_prescaler_exact(next->pclk1_hz, timer->config.tick_hz)) {
        sf_driver_port_unlock(&timer->port);
        err = SF_ERR_NOT_SUPPORTED;
    }
    return err;
}

/* The prescaler loads at the next period unless software forces an update, which
 * also clears the count. Put the count back, so that the period keeps its length. */
static void clock_apply(void *user, const sf_clock_rates_t *now)
{
    sf_timer_handle_t timer = user;
    GPT_TypeDef *regs = timer->controller->regs;
    if (!counts_time(timer)) {
        return;
    }
    const uint32_t cr1 = regs->CR1;
    WRITE_REG(regs->CR1, cr1 & ~GPT_CR1_CEN);
    const uint32_t count = ll_gptim_get_counter(regs);
    ll_gptim_set_prescaler(regs, sf_prescaler_nearest(now->pclk1_hz, timer->config.tick_hz) - 1);
    ll_gptim_generate_update(regs);
    WRITE_REG(regs->CNT, count);
    /* A one-shot that ended meanwhile stays stopped. */
    if (!timer->config.one_shot || !ll_gptim_get_update_flag(regs)) {
        WRITE_REG(regs->CR1, cr1);
    }
}

static void clock_finish(void *user)
{
    sf_driver_port_unlock(&((sf_timer_handle_t)user)->port);
}

/* Fixed-clock timers do not scale with PCLK1. */
static sf_err_t attach(sf_timer_handle_t timer)
{
    return timer->controller->fixed_clock ? SF_OK : sf_clock_attach(&timer->clock);
}

static void detach(sf_timer_handle_t timer)
{
    if (!timer->controller->fixed_clock) {
        sf_clock_detach(&timer->clock);
    }
}

sf_err_t sf_timer_open(const sf_timer_controller_t *controller, const sf_timer_config_t *config,
                       sf_timer_handle_t *out)
{
    if (!controller || !config || !out || !config->tick_hz || !config->period_ticks ||
        config->period_ticks > 65536u) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_timer_handle_t timer = controller->timer;
    sf_err_t err = sf_driver_port_claim(&timer->port, controller->number);
    if (err != SF_OK) {
        return err;
    }
    timer->controller = controller;
    timer->config = *config;
    timer->outputs = 0;
    timer->inputs = 0;
    /* The lock keeps the input clock from changing until the registers match it. */
    err = sf_driver_port_lock(&timer->port, 0);
    if (err != SF_OK) {
        sf_driver_port_release(&timer->port);
        return err;
    }
    timer->clock = (sf_clock_client_t){clock_prepare, clock_apply, clock_finish, timer, NULL};
    err = attach(timer);
    if (err == SF_OK) {
        const uint32_t divider = sf_prescaler_exact(sf_timer_input_hz(controller), config->tick_hz);
        if (divider) {
            sf_timer_prepare(timer, divider - 1);
        } else {
            detach(timer);
            err = SF_ERR_NOT_SUPPORTED;
        }
    }
    sf_driver_port_unlock(&timer->port);
    if (err != SF_OK) {
        sf_driver_port_release(&timer->port);
        return err;
    }
    sf_power_acquire();
    *out = timer;
    return SF_OK;
}

/* Called with capture disabled, so a new run cannot inherit any pending edge. */
static void clear_events(sf_timer_handle_t timer)
{
    uint32_t flags = GPT_SR_UIF;
    if (timer->inputs) {
        flags |= GPT_SR_CC1IF | GPT_SR_CC2IF | GPT_SR_CC3IF | GPT_SR_CC4IF | GPT_SR_CC1OF |
                 GPT_SR_CC2OF | GPT_SR_CC3OF | GPT_SR_CC4OF;
    }
    WRITE_REG(timer->controller->regs->SR, ~flags);
}

sf_err_t sf_timer_start(sf_timer_handle_t timer)
{
    sf_err_t err = sf_timer_lock(timer);
    if (err != SF_OK) {
        return err;
    }
    const sf_timer_controller_t *hw = timer->controller;
    /* One-pulse mode clears CEN before the update IRQ necessarily runs. */
    if (ll_gptim_is_enabled(hw->regs) ||
        ((hw->regs->DIER & GPT_DIER_UIE) && ll_gptim_get_update_flag(hw->regs))) {
        sf_driver_port_unlock(&timer->port);
        return SF_ERR_BUSY;
    }
    ll_gptim_generate_update(hw->regs);
    clear_events(timer);
    if (timer->config.on_update) {
        owners[hw->number - 1] = timer;
        NVIC_ClearPendingIRQ(hw->irq);
        NVIC_SetPriority(hw->irq, 5);
        ll_gptim_enable_update_interrupt(hw->regs);
        NVIC_EnableIRQ(hw->irq);
    }
    /* PWM starts at tick zero. Input latches only arm on a running counter. */
    if (!timer->inputs) {
        WRITE_REG(hw->regs->CCER, timer->outputs);
    }
    ll_gptim_enable(hw->regs);
    if (timer->inputs) {
        WRITE_REG(hw->regs->CCER, timer->inputs);
    }
    sf_driver_port_unlock(&timer->port);
    return SF_OK;
}

static void stop(sf_timer_handle_t timer)
{
    const sf_timer_controller_t *hw = timer->controller;
    if (timer->config.on_update) {
        NVIC_DisableIRQ(hw->irq);
        ll_gptim_disable_update_interrupt(hw->regs);
        NVIC_ClearPendingIRQ(hw->irq);
        owners[hw->number - 1] = NULL;
    }
    WRITE_REG(hw->regs->CCER, 0);
    ll_gptim_disable(hw->regs);
    clear_events(timer);
}

sf_err_t sf_timer_stop(sf_timer_handle_t timer)
{
    sf_err_t err = sf_timer_lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_timer_count(sf_timer_handle_t timer, uint16_t *ticks)
{
    if (!ticks) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_timer_lock(timer);
    if (err == SF_OK) {
        *ticks = ll_gptim_get_counter(timer->controller->regs);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_timer_close(sf_timer_handle_t timer)
{
    sf_err_t err = sf_timer_lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_clock_disable(timer->controller->gate);
        detach(timer);
        sf_driver_port_unlock(&timer->port);
        sf_driver_port_release(&timer->port);
        sf_power_release();
    }
    return err;
}

static void update(sf_timer_handle_t timer)
{
    if (timer && ll_gptim_get_update_flag(timer->controller->regs)) {
        ll_gptim_clear_update_flag(timer->controller->regs);
        timer->config.on_update(timer, timer->config.user);
    }
}

void GPTIM1_IRQHandler(void)
{
    update(owners[0]);
}

void GPTIM2_IRQHandler(void)
{
    update(owners[1]);
}
