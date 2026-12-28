#include "components/i2c_master/internal.h"

enum { IDLE_MS = 50 };

struct sf_i2c_controller {
    const sf_i2c_hw_t *hw;
    sf_i2c_bus_handle_t bus;
    uint8_t number;
};

/* Separate symbols allow the linker to drop unused controllers and their locks. */
static struct sf_i2c_bus bus1, bus2, bus3, bus4;
const sf_i2c_controller_t sf_i2c1 = {&sf_i2c_hw1, &bus1, 1};
const sf_i2c_controller_t sf_i2c2 = {&sf_i2c_hw2, &bus2, 2};
const sf_i2c_controller_t sf_i2c3 = {&sf_i2c_hw3, &bus3, 3};
const sf_i2c_controller_t sf_i2c4 = {&sf_i2c_hw4, &bus4, 4};

sf_err_t sf_i2c_open(const sf_i2c_controller_t *controller, const sf_i2c_bus_config_t *config,
                     sf_i2c_bus_handle_t *out)
{
    if (!controller || !config || !out || !config->clock_hz) {
        return SF_ERR_INVALID_ARG;
    }
    sf_i2c_bus_handle_t bus = controller->bus;
    sf_err_t status = sf_driver_port_claim(&bus->port, controller->number);
    if (status != SF_OK) {
        return status;
    }
    status = sf_sem_init(&bus->finished, 0, 1) ? sf_i2c_hw_open(controller->hw, config->clock_hz)
                                               : SF_ERR_NO_MEM;
    if (status != SF_OK) {
        sf_sem_deinit(&bus->finished);
        sf_driver_port_release(&bus->port);
        return status;
    }
    bus->hw = controller->hw;
    bus->clock_hz = config->clock_hz;
    *out = bus;
    return SF_OK;
}

sf_err_t sf_i2c_close(sf_i2c_bus_handle_t bus)
{
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_i2c_lock_idle(bus, 0);
    if (status != SF_OK) {
        return status;
    }
    sf_i2c_hw_close(bus->hw);
    sf_sem_deinit(&bus->finished);
    sf_driver_port_unlock(&bus->port);
    sf_driver_port_release(&bus->port);
    return SF_OK;
}

static void finished(void *context, sf_err_t result)
{
    sf_i2c_bus_handle_t bus = context;
    bus->result = result;
    sf_sem_give(&bus->finished);
}

/* Sleep while the interrupt handler moves each byte. The caller holds the port
 * lock, so no other transaction or cancellation can reach the controller. */
static sf_err_t blocking_transfer(sf_i2c_bus_handle_t bus, uint32_t hz, uint8_t address,
                                  const void *tx, size_t tx_size, void *rx, size_t rx_size)
{
    (void)sf_sem_take(&bus->finished, 0);
    sf_err_t err =
        sf_i2c_hw_transfer_async(bus->hw, hz, address, tx, tx_size, rx, rx_size, finished, bus);
    if (err != SF_OK) {
        return err;
    }
    /* A device may stretch every byte, so bound the time without progress. */
    size_t remaining = tx_size + rx_size;
    while (!sf_sem_take(&bus->finished, IDLE_MS)) {
        size_t next = sf_i2c_hw_remaining(bus->hw);
        if (next == remaining) {
            /* No callback follows a cancel. One that won the race has already given. */
            sf_i2c_hw_cancel(bus->hw);
            return sf_sem_take(&bus->finished, 0) ? bus->result : SF_ERR_TIMEOUT;
        }
        remaining = next;
    }
    return bus->result;
}

static sf_err_t transfer(const sf_i2c_device_t *device, const void *tx, size_t tx_size, void *rx,
                         size_t rx_size, uint32_t wait_ms)
{
    if (!sf_i2c_valid_device(device)) {
        return SF_ERR_INVALID_ARG;
    }
    sf_i2c_bus_handle_t bus = device->bus;
    sf_err_t err = sf_i2c_lock_idle(bus, wait_ms);
    if (err == SF_OK) {
        uint32_t hz = device->clock_hz ? device->clock_hz : bus->clock_hz;
        uint8_t address = (uint8_t)device->address;
        /* Bare metal and early boot poll instead. */
        err = sf_sem_can_block()
                  ? blocking_transfer(bus, hz, address, tx, tx_size, rx, rx_size)
                  : sf_i2c_hw_transfer(bus->hw, hz, address, tx, tx_size, rx, rx_size);
        sf_driver_port_unlock(&bus->port);
    }
    return err;
}

sf_err_t sf_i2c_write(const sf_i2c_device_t *device, const void *data, size_t size,
                      uint32_t wait_ms)
{
    return data && size ? transfer(device, data, size, NULL, 0, wait_ms) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_i2c_read(const sf_i2c_device_t *device, void *data, size_t size, uint32_t wait_ms)
{
    return data && size ? transfer(device, NULL, 0, data, size, wait_ms) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_i2c_write_read(const sf_i2c_device_t *device, const void *tx, size_t tx_size, void *rx,
                           size_t rx_size, uint32_t wait_ms)
{
    if (!tx || !tx_size || !rx || !rx_size) {
        return SF_ERR_INVALID_ARG;
    }
    return transfer(device, tx, tx_size, rx, rx_size, wait_ms);
}

sf_err_t sf_i2c_read_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t *value,
                          uint32_t wait_ms)
{
    return sf_i2c_write_read(device, &reg, 1, value, 1, wait_ms);
}

sf_err_t sf_i2c_write_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t value,
                           uint32_t wait_ms)
{
    const uint8_t data[] = {reg, value};
    return sf_i2c_write(device, data, sizeof(data), wait_ms);
}
