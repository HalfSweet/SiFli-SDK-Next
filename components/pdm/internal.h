#ifndef SF_PDM_INTERNAL_H
#define SF_PDM_INTERNAL_H

#include "components/pdm/pdm.h"
#include "components/audio/port.h"
#include "ll_pdm.h"

struct sf_pdm_controller {
    PDM_TypeDef *regs;
    sf_gate_t gate;
    uint8_t number;
    sf_pdm_handle_t mic;
};

struct sf_pdm {
    sf_audio_port_t port;
    PDM_TypeDef *regs;
    sf_pdm_config_t config;
    uint8_t gain_l, gain_r;
};

void sf_pdm_configure_filters(PDM_TypeDef *regs, uint32_t hz);

#endif
