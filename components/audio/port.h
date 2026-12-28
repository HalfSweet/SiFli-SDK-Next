#ifndef SF_AUDIO_PORT_H
#define SF_AUDIO_PORT_H

#include "components/clock/gate.h"
#include "components/driver/port.h"

typedef struct {
    sf_driver_port_t driver;
    sf_gate_t gate;
} sf_audio_port_t;

sf_err_t sf_audio_claim(sf_audio_port_t *port, uint8_t number, sf_gate_t gate);
sf_err_t sf_audio_lock(sf_audio_port_t *port);
void sf_audio_unlock(sf_audio_port_t *port);
void sf_audio_reset(const sf_audio_port_t *port);
void sf_audio_release(sf_audio_port_t *port);

#endif
