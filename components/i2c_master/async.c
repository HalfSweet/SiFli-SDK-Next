#include "components/i2c_master/internal.h"
#include "components/power/lock.h"

/* Completion and cancellation can race. Only one of them drops the hold. */
static void idle(sf_i2c_bus_handle_t bus)
{
    if (atomic_exchange(&bus->active, false)) {
        sf_power_release();
    }
}

static void complete(void *context, sf_err_t result)
{
    sf_i2c_bus_handle_t bus = context;
    sf_i2c_done_t done = bus->done;
    void *user = bus->user;
    idle(bus);
    done(user, result);
}

static sf_err_t submit(const sf_i2c_device_t *device, const void *tx, size_t tx_size, void *rx,
                       size_t rx_size, sf_i2c_done_t done, void *user)
{
    if (!sf_i2c_valid_device(device) || !done) {
        return SF_ERR_INVALID_ARG;
    }
    sf_i2c_bus_handle_t bus = device->bus;
    sf_err_t result = sf_i2c_lock_idle(bus, 0);
    if (result != SF_OK) {
        return result;
    }
    const uint32_t hz = device->clock_hz ? device->clock_hz : bus->clock_hz;
    bus->done = done;
    bus->user = user;
    sf_power_acquire();
    atomic_store(&bus->active, true);
    result = sf_i2c_hw_transfer_async(bus->hw, hz, (uint8_t)device->address, tx, tx_size, rx,
                                      rx_size, complete, bus);
    if (result != SF_OK) {
        idle(bus);
    }
    sf_driver_port_unlock(&bus->port);
    return result;
}

sf_err_t sf_i2c_write_async(const sf_i2c_device_t *device, const void *data, size_t size,
                            sf_i2c_done_t done, void *user)
{
    return data && size ? submit(device, data, size, NULL, 0, done, user) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_i2c_read_async(const sf_i2c_device_t *device, void *data, size_t size,
                           sf_i2c_done_t done, void *user)
{
    return data && size ? submit(device, NULL, 0, data, size, done, user) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_i2c_write_read_async(const sf_i2c_device_t *device, const void *tx, size_t tx_size,
                                 void *rx, size_t rx_size, sf_i2c_done_t done, void *user)
{
    if (!tx || !tx_size || !rx || !rx_size) {
        return SF_ERR_INVALID_ARG;
    }
    return submit(device, tx, tx_size, rx, rx_size, done, user);
}

sf_err_t sf_i2c_cancel(sf_i2c_bus_handle_t bus)
{
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t result = sf_driver_port_lock(&bus->port, 0);
    if (result == SF_OK) {
        if (atomic_load(&bus->active)) {
            sf_i2c_hw_cancel(bus->hw);
            idle(bus);
        }
        sf_driver_port_unlock(&bus->port);
    }
    return result;
}
