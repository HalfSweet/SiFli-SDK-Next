#ifndef SF_TIMER_INTERNAL_H
#define SF_TIMER_INTERNAL_H
#include "components/timer/timer.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/driver/port.h"
#include "components/cmsis/cm33.h"
#include "ll_gptim.h"

struct sf_timer_controller {
    GPT_TypeDef *regs;
    IRQn_Type irq;
    sf_gate_t gate;
    uint8_t number;
    bool fixed_clock;
    sf_timer_handle_t timer;
};

struct sf_timer {
    sf_driver_port_t port;
    const sf_timer_controller_t *controller;
    sf_timer_config_t config;
    uint32_t outputs;
    uint32_t inputs; /* Capture enable and polarity bits for CCER, exclusive with outputs. */
    sf_clock_client_t clock;
};

static inline sf_err_t sf_timer_lock(sf_timer_handle_t timer)
{
    if (!timer) {
        return SF_ERR_INVALID_ARG;
    }
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&timer->port, 0);
}

uint32_t sf_timer_input_hz(const sf_timer_controller_t *controller);
void sf_timer_prepare(sf_timer_handle_t timer, uint16_t prescaler);
#endif
