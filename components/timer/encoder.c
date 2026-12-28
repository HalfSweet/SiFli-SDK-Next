#include "components/timer/encoder.h"
#include "components/timer/internal.h"
#include <stddef.h>

/* Keep the generic timer handle private. Starting a timer reloads its period,
 * and configuring capture or PWM would change the encoder's phase inputs. */
struct sf_encoder {
    sf_timer_handle_t timer;
};

static struct sf_encoder encoders[2];

sf_err_t sf_encoder_open(const sf_timer_controller_t *controller, const sf_encoder_config_t *config,
                         sf_encoder_handle_t *out)
{
    if ((controller != &sf_gptim1 && controller != &sf_gptim2) || !config || !out ||
        config->filter > 15) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }

    /* Unity prescaling. In encoder mode the two phase inputs provide the
     * counter clock and the internal clock still drives the input filters. */
    const sf_timer_config_t base = {
        .tick_hz = sf_timer_input_hz(controller),
        .period_ticks = 65536,
    };
    sf_timer_handle_t timer;
    sf_err_t err = sf_timer_open(controller, &base, &timer);
    if (err != SF_OK) {
        return err;
    }

    GPT_TypeDef *regs = controller->regs;
    ll_gptim_set_slave_mode(regs, LL_GPTIM_SLAVE_MODE_ENCODER3);
    for (unsigned phase = 1; phase <= 2; ++phase) {
        ll_gptim_set_channel_direction(regs, phase, LL_GPTIM_CHANNEL_INPUT_TIx);
        ll_gptim_set_input_capture_config(regs, phase, 0, config->filter);
    }
    WRITE_REG(regs->SR, ~(GPT_SR_CC1IF | GPT_SR_CC2IF | GPT_SR_CC1OF | GPT_SR_CC2OF));
    timer->inputs = GPT_CCER_CC1E | GPT_CCER_CC2E | (config->reverse ? GPT_CCER_CC1P : 0);
    WRITE_REG(regs->CCER, timer->inputs);
    ll_gptim_enable(regs);
    sf_encoder_handle_t encoder = &encoders[controller->number - 1];
    encoder->timer = timer;
    *out = encoder;
    return SF_OK;
}

sf_err_t sf_encoder_read(sf_encoder_handle_t encoder, uint16_t *ticks)
{
    if (!encoder || !ticks) {
        return SF_ERR_INVALID_ARG;
    }
    return encoder->timer ? sf_timer_count(encoder->timer, ticks) : SF_ERR_INVALID_STATE;
}

sf_err_t sf_encoder_close(sf_encoder_handle_t encoder)
{
    if (!encoder) {
        return SF_ERR_INVALID_ARG;
    }
    if (!encoder->timer) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_timer_close(encoder->timer);
    if (err == SF_OK) {
        encoder->timer = NULL;
    }
    return err;
}
