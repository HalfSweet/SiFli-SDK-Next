#ifndef SF_ATIM_INTERNAL_H
#define SF_ATIM_INTERNAL_H
#include "components/atim/atim.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/driver/port.h"
#include "components/cmsis/cm33.h"
#include "ll_atim.h"

struct sf_atim_controller {
    ATIM_TypeDef *regs;
    IRQn_Type irq;
    sf_gate_t gate;
    uint8_t number;
    sf_atim_handle_t timer;
};

struct sf_atim {
    sf_driver_port_t port;
    const sf_atim_controller_t *controller;
    sf_atim_config_t config;
    uint32_t outputs;
    volatile bool armed;
    sf_clock_client_t clock;
};

bool sf_atim_hw_valid(const sf_atim_controller_t *controller);
void sf_atim_irq(sf_atim_handle_t timer);

#endif
