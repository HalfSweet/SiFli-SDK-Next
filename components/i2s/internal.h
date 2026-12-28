#ifndef SF_I2S_INTERNAL_H
#define SF_I2S_INTERNAL_H

#include "components/i2s/i2s.h"
#include "components/audio/port.h"
#include "ll_i2s.h"

struct sf_i2s_controller {
    I2S_TypeDef *regs;
    sf_gate_t gate;
    uint8_t number;
    bool has_tx;
    sf_i2s_handle_t stream;
};

struct sf_i2s {
    sf_audio_port_t port;
    const sf_i2s_controller_t *controller;
    uint16_t lr_div;
    uint8_t bclk_div;
    bool pll;
    bool slave;
};

void sf_i2s_select_serial(I2S_TypeDef *regs);

#endif
