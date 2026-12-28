#include "components/atim/internal.h"
#include "components/clock/prescaler.h"
#include "components/power/lock.h"
#include <stddef.h>

static sf_err_t lock(sf_atim_handle_t timer)
{
    if (!timer) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&timer->port, 0);
}

static bool fault(ATIM_TypeDef *regs)
{
    return READ_BIT(regs->SR, ATIM_SR_BIF | ATIM_SR_B2IF | ATIM_SR_SBIF);
}

static void prepare(sf_atim_handle_t timer, uint16_t prescaler)
{
    const sf_atim_controller_t *hw = timer->controller;
    ATIM_TypeDef *regs = hw->regs;
    sf_clock_enable(hw->gate);
    sf_clock_reset(hw->gate);
    WRITE_REG(regs->CR1,
              ATIM_CR1_URS | ATIM_CR1_ARPE | (timer->config.one_shot ? ATIM_CR1_OPM : 0));
    ll_atim_set_repetition(regs, timer->config.repetition);
    ll_atim_set_prescaler(regs, prescaler);
    ll_atim_set_auto_reload(regs, timer->config.period_ticks - 1);
    ll_atim_generate_update(regs);
    ll_atim_clear_update_flag(regs);
}

static sf_err_t clock_prepare(void *user, const sf_clock_rates_t *next)
{
    sf_atim_handle_t timer = user;
    sf_err_t err = sf_driver_port_lock(&timer->port, 0);
    if (err != SF_OK) {
        return err;
    }
    if (!sf_prescaler_exact(next->pclk1_hz, timer->config.tick_hz)) {
        err = SF_ERR_NOT_SUPPORTED;
    } else if (timer->config.repetition && ll_atim_is_enabled(timer->controller->regs)) {
        err = SF_ERR_BUSY; /* clock_apply would restart the repetition count. */
    }
    if (err != SF_OK) {
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

/* The prescaler loads at the next period unless software forces an update, which
 * also clears the count. Put the count back, so that the period keeps its length. */
static void clock_apply(void *user, const sf_clock_rates_t *now)
{
    sf_atim_handle_t timer = user;
    ATIM_TypeDef *regs = timer->controller->regs;
    const uint32_t cr1 = regs->CR1;
    WRITE_REG(regs->CR1, cr1 & ~ATIM_CR1_CEN);
    const uint32_t count = ll_atim_get_counter(regs);
    ll_atim_set_prescaler(regs, sf_prescaler_nearest(now->pclk1_hz, timer->config.tick_hz) - 1);
    ll_atim_generate_update(regs);
    WRITE_REG(regs->CNT, count);
    /* A one-shot that ended meanwhile stays stopped. */
    if (!timer->config.one_shot || !ll_atim_get_update_flag(regs)) {
        WRITE_REG(regs->CR1, cr1);
    }
}

static void clock_finish(void *user)
{
    sf_driver_port_unlock(&((sf_atim_handle_t)user)->port);
}

sf_err_t sf_atim_open(const sf_atim_controller_t *controller, const sf_atim_config_t *config,
                      sf_atim_handle_t *out)
{
    if (!sf_atim_hw_valid(controller) || !config || !out || !config->tick_hz ||
        config->period_ticks < 2) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_atim_handle_t timer = controller->timer;
    sf_err_t err = sf_driver_port_claim(&timer->port, controller->number);
    if (err != SF_OK) {
        return err;
    }
    timer->controller = controller;
    timer->config = *config;
    timer->outputs = 0;
    /* The lock keeps PCLK1 from changing until the registers match it. */
    err = sf_driver_port_lock(&timer->port, 0);
    if (err != SF_OK) {
        sf_driver_port_release(&timer->port);
        return err;
    }
    timer->clock = (sf_clock_client_t){clock_prepare, clock_apply, clock_finish, timer, NULL};
    err = sf_clock_attach(&timer->clock);
    if (err == SF_OK) {
        const uint32_t divider =
            sf_prescaler_exact(sf_clock_get_hz(SF_CLOCK_PCLK1), config->tick_hz);
        if (divider) {
            prepare(timer, divider - 1);
        } else {
            sf_clock_detach(&timer->clock);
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

static void stop(sf_atim_handle_t timer)
{
    const sf_atim_controller_t *hw = timer->controller;
    ATIM_TypeDef *regs = hw->regs;
    if (timer->armed) {
        NVIC_DisableIRQ(hw->irq);
        ll_atim_disable_update_interrupt(regs);
        NVIC_ClearPendingIRQ(hw->irq);
        timer->armed = false;
    }
    ll_atim_disable_main_output(regs);
    WRITE_REG(regs->CCER, 0);
    ll_atim_disable(regs);
    ll_atim_clear_update_flag(regs);
}

sf_err_t sf_atim_start(sf_atim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err != SF_OK) {
        return err;
    }
    const sf_atim_controller_t *hw = timer->controller;
    ATIM_TypeDef *regs = hw->regs;
    if (ll_atim_is_enabled(regs) || (timer->armed && ll_atim_get_update_flag(regs))) {
        /* The final one-shot event can remain pending with CEN already clear. */
        err = SF_ERR_BUSY;
    } else if (fault(regs)) {
        err = SF_ERR_IO;
    } else {
        ll_atim_generate_update(regs);
        ll_atim_clear_update_flag(regs);
        if (timer->config.on_update) {
            timer->armed = true;
            NVIC_ClearPendingIRQ(hw->irq);
            NVIC_SetPriority(hw->irq, 5);
            ll_atim_enable_update_interrupt(regs);
            NVIC_EnableIRQ(hw->irq);
        }
        if (timer->outputs) {
            WRITE_REG(regs->CCER, timer->outputs);
            ll_atim_enable_main_output(regs);
            if (!READ_BIT(regs->BDTR, ATIM_BDTR_MOE) || fault(regs)) {
                stop(timer);
                err = SF_ERR_IO;
            }
        }
        if (err == SF_OK) {
            ll_atim_enable(regs);
        }
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}

sf_err_t sf_atim_stop(sf_atim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_atim_count(sf_atim_handle_t timer, uint32_t *ticks)
{
    if (!ticks) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        *ticks = ll_atim_get_counter(timer->controller->regs);
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

sf_err_t sf_atim_close(sf_atim_handle_t timer)
{
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        stop(timer);
        sf_clock_disable(timer->controller->gate);
        sf_clock_detach(&timer->clock);
        sf_driver_port_unlock(&timer->port);
        sf_driver_port_release(&timer->port);
        sf_power_release();
    }
    return err;
}

sf_err_t sf_atim_pwm_set(sf_atim_handle_t timer, unsigned channel, uint32_t high_ticks)
{
    if (channel < 1 || channel > 4) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err != SF_OK) {
        return err;
    }
    ATIM_TypeDef *regs = timer->controller->regs;
    uint32_t enable = ATIM_CCER_CC1E << (4 * (channel - 1));
    if (timer->config.one_shot) {
        err = SF_ERR_NOT_SUPPORTED;
    } else if (high_ticks > timer->config.period_ticks) {
        err = SF_ERR_INVALID_ARG;
    } else if (fault(regs) || (ll_atim_is_enabled(regs) && timer->outputs &&
                               !READ_BIT(regs->BDTR, ATIM_BDTR_MOE))) {
        err = SF_ERR_IO;
    } else if (ll_atim_is_enabled(regs) && !(timer->outputs & enable)) {
        err = SF_ERR_BUSY;
    } else {
        if (!(timer->outputs & enable)) {
            ll_atim_set_channel_oc_mode(regs, channel, LL_ATIM_OC_MODE_PWM1);
            ll_atim_set_channel_preload(regs, channel, 1);
            timer->outputs |= enable;
        }
        ll_atim_set_compare(regs, channel, high_ticks);
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}

sf_err_t sf_atim_pwm_disable(sf_atim_handle_t timer, unsigned channel)
{
    if (channel < 1 || channel > 4) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = lock(timer);
    if (err == SF_OK) {
        ATIM_TypeDef *regs = timer->controller->regs;
        timer->outputs &= ~(ATIM_CCER_CC1E << (4 * (channel - 1)));
        ll_atim_disable_channel(regs, channel);
        if (!timer->outputs) {
            ll_atim_disable_main_output(regs);
        }
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}

void sf_atim_irq(sf_atim_handle_t timer)
{
    if (timer->armed && ll_atim_get_update_flag(timer->controller->regs)) {
        ll_atim_clear_update_flag(timer->controller->regs);
        timer->config.on_update(timer, timer->config.user);
    }
}
