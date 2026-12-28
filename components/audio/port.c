#include "components/audio/port.h"
#include "components/cmsis/cm33.h"

sf_err_t sf_audio_claim(sf_audio_port_t *port, uint8_t number, sf_gate_t gate)
{
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_driver_port_claim(&port->driver, number);
    if (err != SF_OK) {
        return err;
    }
    port->gate = gate;
    sf_clock_enable(gate);
    return SF_OK;
}

sf_err_t sf_audio_lock(sf_audio_port_t *port)
{
    return __get_IPSR() ? SF_ERR_INVALID_STATE : sf_driver_port_lock(&port->driver, 0);
}

void sf_audio_unlock(sf_audio_port_t *port)
{
    sf_driver_port_unlock(&port->driver);
}

void sf_audio_reset(const sf_audio_port_t *port)
{
    sf_clock_reset(port->gate);
}

void sf_audio_release(sf_audio_port_t *port)
{
    sf_clock_disable(port->gate);
    sf_driver_port_release(&port->driver);
}
