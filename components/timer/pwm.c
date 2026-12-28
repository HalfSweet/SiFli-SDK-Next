#include "components/timer/pwm.h"
#include "components/timer/internal.h"

sf_err_t sf_pwm_set(sf_timer_handle_t timer, unsigned channel, uint32_t high_ticks)
{
    if (channel < 1 || channel > 4 || high_ticks > UINT16_MAX) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_timer_lock(timer);
    if (err != SF_OK) {
        return err;
    }
    GPT_TypeDef *regs = timer->controller->regs;
    uint32_t enable = GPT_CCER_CC1E << ((channel - 1u) * 4);
    if (timer->inputs) {
        err = SF_ERR_BUSY;
    } else if (timer->config.one_shot || timer->config.period_ticks > UINT16_MAX) {
        err = SF_ERR_NOT_SUPPORTED;
    } else if (high_ticks > timer->config.period_ticks) {
        err = SF_ERR_INVALID_ARG;
    } else if (ll_gptim_is_enabled(regs) && !(timer->outputs & enable)) {
        err = SF_ERR_BUSY;
    } else {
        if (!(timer->outputs & enable)) {
            ll_gptim_set_output_compare_mode(regs, channel, LL_GPTIM_OC_MODE_PWM1);
            ll_gptim_set_output_compare_preload(regs, channel, 1);
            timer->outputs |= enable;
        }
        ll_gptim_set_compare(regs, channel, high_ticks);
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}

sf_err_t sf_pwm_disable(sf_timer_handle_t timer, unsigned channel)
{
    if (channel < 1 || channel > 4) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_timer_lock(timer);
    if (err == SF_OK) {
        if (timer->inputs) {
            err = SF_ERR_BUSY;
        } else {
            ll_gptim_disable_channel(timer->controller->regs, channel);
            timer->outputs &= ~(GPT_CCER_CC1E << ((channel - 1u) * 4));
        }
        sf_driver_port_unlock(&timer->port);
    }
    return err;
}
