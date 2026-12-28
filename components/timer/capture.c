#include "components/timer/capture.h"
#include "components/timer/internal.h"
#include <stddef.h>

static sf_err_t configure(sf_timer_handle_t timer, unsigned channel,
                          const sf_capture_config_t *config)
{
    if (channel < 1 || channel > 4) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t polarity = 0;
    unsigned prescaler = 0;
    if (config) {
        if (config->filter > 15 || (unsigned)config->edge > SF_CAPTURE_BOTH) {
            return SF_ERR_INVALID_ARG;
        }
        switch (config->divider) {
        case 0:
        case 1:
            break;
        case 2:
            prescaler = 1;
            break;
        case 4:
            prescaler = 2;
            break;
        case 8:
            prescaler = 3;
            break;
        default:
            return SF_ERR_INVALID_ARG;
        }
        if (config->edge != SF_CAPTURE_RISING) {
            polarity = GPT_CCER_CC1P;
            if (config->edge == SF_CAPTURE_BOTH) {
                polarity |= GPT_CCER_CC1NP;
            }
        }
    }

    sf_err_t err = sf_timer_lock(timer);
    if (err != SF_OK) {
        return err;
    }
    GPT_TypeDef *regs = timer->controller->regs;
    if (timer->config.one_shot) {
        err = SF_ERR_NOT_SUPPORTED;
    } else if (timer->outputs || ll_gptim_is_enabled(regs)) {
        err = SF_ERR_BUSY;
    } else {
        unsigned shift = (channel - 1u) * 4;
        timer->inputs &= ~((GPT_CCER_CC1E | GPT_CCER_CC1P | GPT_CCER_CC1NP) << shift);
        if (config) {
            ll_gptim_set_channel_direction(regs, channel, LL_GPTIM_CHANNEL_INPUT_TIx);
            ll_gptim_set_input_capture_config(regs, channel, prescaler, config->filter);
            timer->inputs |= (GPT_CCER_CC1E | polarity) << shift;
        } else {
            ll_gptim_set_input_capture_config(regs, channel, 0, 0);
            ll_gptim_set_channel_direction(regs, channel, LL_GPTIM_CHANNEL_OUTPUT);
        }
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}

sf_err_t sf_capture_set(sf_timer_handle_t timer, unsigned channel,
                        const sf_capture_config_t *config)
{
    return config ? configure(timer, channel, config) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_capture_disable(sf_timer_handle_t timer, unsigned channel)
{
    return configure(timer, channel, NULL);
}

sf_err_t sf_capture_read(sf_timer_handle_t timer, unsigned channel, sf_capture_sample_t *sample)
{
    if (!sample || channel < 1 || channel > 4) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_timer_lock(timer);
    if (err != SF_OK) {
        return err;
    }
    GPT_TypeDef *regs = timer->controller->regs;
    uint32_t enable = GPT_CCER_CC1E << ((channel - 1u) * 4);
    if (!(timer->inputs & enable) || !ll_gptim_is_enabled(regs)) {
        err = SF_ERR_INVALID_STATE;
    } else if (!ll_gptim_get_channel_flag(regs, channel)) {
        err = SF_ERR_BUSY;
    } else {
        /* Reading the input CCR consumes CCxIF. Clearing it again could lose a
         * new edge. Check CCxOF afterwards to include a racing overwrite. */
        sample->ticks = ll_gptim_get_capture(regs, channel);
        sample->overcapture = ll_gptim_get_overcapture_flag(regs, channel);
        if (sample->overcapture) {
            ll_gptim_clear_overcapture_flag(regs, channel);
        }
    }
    sf_driver_port_unlock(&timer->port);
    return err;
}
