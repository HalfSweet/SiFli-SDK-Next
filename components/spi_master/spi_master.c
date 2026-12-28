#include "components/spi_master/port.h"

/* An async transfer reserves the bus without keeping a task-owned mutex
 * locked across the interrupt that completes it. */
static sf_err_t lock_idle(sf_spi_bus_handle_t bus, uint32_t wait_ms)
{
    sf_err_t status = sf_driver_port_lock(&bus->port, wait_ms);
    if (status == SF_OK && sf_spi_port_active(bus)) {
        sf_driver_port_unlock(&bus->port);
        return SF_ERR_BUSY;
    }
    return status;
}

sf_err_t sf_spi_open(const sf_spi_controller_t *controller, const sf_spi_bus_config_t *config,
                     sf_spi_bus_handle_t *out)
{
    if (!controller || !config || !out) {
        return SF_ERR_INVALID_ARG;
    }
    sf_spi_bus_handle_t bus = controller->bus;
    sf_err_t status = sf_driver_port_claim(&bus->port, controller->number);
    if (status != SF_OK) {
        return status;
    }
    status = sf_spi_port_open(controller, config);
    if (status != SF_OK) {
        sf_driver_port_release(&bus->port);
        return status;
    }
    bus->loopback = config->loopback;
    bus->dma = config->dma;
    bus->closing = false;
    *out = bus;
    return SF_OK;
}

sf_err_t sf_spi_close(sf_spi_bus_handle_t bus)
{
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = lock_idle(bus, 0);
    if (status != SF_OK) {
        return status;
    }
    bus->closing = true;
    status = sf_spi_port_close(bus);
    sf_driver_port_unlock(&bus->port);
    if (status == SF_OK) {
        sf_driver_port_release(&bus->port);
    }
    return status;
}

static sf_err_t transfer(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                         uint32_t wait_ms, bool circular, sf_dma_callback_t callback, void *user)
{
    if (!device || !size || (!tx && !rx) || (circular && (size & 1u))) {
        return SF_ERR_INVALID_ARG;
    }
    sf_spi_bus_handle_t bus = device->bus;
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    if (bus->closing) {
        return SF_ERR_INVALID_STATE;
    }
    if ((callback && !bus->dma) || (bus->dma && (!tx || !rx))) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (tx && rx && (bus->dma || tx != rx)) {
        uintptr_t a = (uintptr_t)tx;
        uintptr_t b = (uintptr_t)rx;
        if ((a < b ? b - a : a - b) < size) {
            return SF_ERR_INVALID_ARG;
        }
    }
    sf_spi_target_t target;
    sf_err_t status =
        sf_spi_target_init(&target, bus->loopback, device->clock_hz, device->mode, device->cs);
    if (status != SF_OK) {
        return status;
    }
    status = lock_idle(bus, wait_ms);
    if (status == SF_OK) {
        status = callback
                     ? sf_spi_port_start(device, &target, tx, rx, size, circular, callback, user)
                     : sf_spi_port_transfer(bus, &target, tx, rx, size);
        sf_driver_port_unlock(&bus->port);
    }
    return status;
}

sf_err_t sf_spi_transfer(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                         uint32_t wait_ms)
{
    return transfer(device, tx, rx, size, wait_ms, false, NULL, NULL);
}

sf_err_t sf_spi_transfer_async(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                               sf_dma_callback_t callback, void *user)
{
    return callback ? transfer(device, tx, rx, size, 0, false, callback, user) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_spi_start_circular(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                               sf_dma_callback_t callback, void *user)
{
    return callback ? transfer(device, tx, rx, size, 0, true, callback, user) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_spi_stop(const sf_spi_device_t *device)
{
    if (!device) {
        return SF_ERR_INVALID_ARG;
    }
    sf_spi_bus_handle_t bus = device->bus;
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t status = sf_driver_port_lock(&bus->port, 0);
    if (status == SF_OK) {
        status = sf_spi_port_stop(device);
        sf_driver_port_unlock(&bus->port);
    }
    return status;
}
