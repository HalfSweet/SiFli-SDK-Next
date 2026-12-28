#ifndef SF_I2C_MASTER_INTERNAL_H
#define SF_I2C_MASTER_INTERNAL_H

#include "components/i2c_master/i2c_master.h"
#include "components/driver/port.h"
#include "components/i2c/i2c.h"
#include "components/runtime/semaphore.h"
#include <stdatomic.h>
#include <stdbool.h>

struct sf_i2c_bus {
    sf_driver_port_t port;
    const sf_i2c_hw_t *hw;
    uint32_t clock_hz;
    atomic_bool active;
    sf_i2c_done_t done;
    void *user;
    /* Synchronous transfer of the task that holds the port lock. */
    sf_sem_t finished;
    sf_err_t result;
};

static inline bool sf_i2c_valid_device(const sf_i2c_device_t *device)
{
    return device && device->bus && device->address >= 0x08 && device->address <= 0x77;
}

/* The task mutex protects submissions and polling. An IRQ never owns or
 * releases the mutex. The reservation outlives the submitting task's lock. */
static inline sf_err_t sf_i2c_lock_idle(sf_i2c_bus_handle_t bus, uint32_t wait_ms)
{
    sf_err_t status = sf_driver_port_lock(&bus->port, wait_ms);
    if (status == SF_OK && atomic_load(&bus->active)) {
        sf_driver_port_unlock(&bus->port);
        return SF_ERR_BUSY;
    }
    return status;
}

#endif
