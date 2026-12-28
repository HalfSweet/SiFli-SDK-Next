#include "components/driver/port.h"
#include "components/power/lock.h"

sf_err_t sf_driver_port_claim(sf_driver_port_t *port, uint8_t number)
{
    if (!port) {
        return SF_ERR_INVALID_ARG;
    }
    if (port->mutex.initialized) {
        return SF_ERR_BUSY;
    }
    if (!sf_mutex_init(&port->mutex)) {
        return SF_ERR_NO_MEM;
    }
    port->number = number;
    return SF_OK;
}

void sf_driver_port_release(sf_driver_port_t *port)
{
    if (port) {
        sf_mutex_deinit(&port->mutex);
    }
}

sf_err_t sf_driver_port_lock(sf_driver_port_t *port, uint32_t wait_ms)
{
    if (!port || wait_ms > SF_DRIVER_MAX_WAIT_MS) {
        return SF_ERR_INVALID_ARG;
    }
    if (!port->mutex.initialized) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sf_mutex_take(&port->mutex, wait_ms)) {
        return wait_ms ? SF_ERR_TIMEOUT : SF_ERR_BUSY;
    }
    /* The operation that follows depends on the controller clocks. */
    sf_power_acquire();
    return SF_OK;
}

void sf_driver_port_unlock(sf_driver_port_t *port)
{
    if (port) {
        sf_power_release();
        sf_mutex_give(&port->mutex);
    }
}
