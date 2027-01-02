#include "components/timer/internal.h"
#include "components/clock/clock.h"

static struct sf_timer first, second;
const sf_timer_controller_t sf_gptim1 = {hwp_gptim1, GPTIM1_IRQn, SF_GATE_GPTIM1, 1, false, &first};
const sf_timer_controller_t sf_gptim2 = {hwp_gptim2, GPTIM2_IRQn, SF_GATE_GPTIM2,
                                         2,          false,       &second};

uint32_t sf_timer_input_hz(const sf_timer_controller_t *controller)
{
    /* On SF32LB58 both HCPU GPTIM1 and GPTIM2 follow PCLK1. */
    (void)controller;
    return sf_clock_get_hz(SF_CLOCK_PCLK1);
}

void sf_timer_prepare(sf_timer_handle_t timer, uint16_t prescaler)
{
    GPT_TypeDef *regs = timer->controller->regs;
    sf_clock_enable(timer->controller->gate);
    sf_clock_reset(timer->controller->gate);
    /* Software update loads buffered values without requesting an interrupt. */
    WRITE_REG(regs->CR1, GPT_CR1_URS | GPT_CR1_ARPE | (timer->config.one_shot ? GPT_CR1_OPM : 0));
    ll_gptim_set_prescaler(regs, prescaler);
    ll_gptim_set_auto_reload(regs, timer->config.period_ticks - 1);
    ll_gptim_generate_update(regs);
    ll_gptim_clear_update_flag(regs);
}
