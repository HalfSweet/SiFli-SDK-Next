#include "components/spi_master/port.h"
#include "components/dma/irq.h"

static sf_err_t release_channels(sf_spi_bus_handle_t bus)
{
    sf_err_t tx = bus->tx_held ? sf_dma_release(bus->tx) : SF_OK;
    sf_err_t rx = bus->rx_held ? sf_dma_release(bus->rx) : SF_OK;
    bus->tx_held = tx != SF_OK;
    bus->rx_held = rx != SF_OK;
    return tx == SF_OK ? rx : tx;
}

sf_err_t sf_spi_port_open(const sf_spi_controller_t *controller, const sf_spi_bus_config_t *config)
{
    sf_spi_bus_handle_t bus = controller->bus;
    /* Retry any lease release left incomplete by an earlier failed open. */
    sf_err_t status = release_channels(bus);
    if (status != SF_OK) {
        return status;
    }
    if (config->dma) {
        status = sf_dma_acquire(controller->rx_request, &bus->rx);
        if (status != SF_OK) {
            return status;
        }
        bus->rx_held = true;
        status = sf_dma_acquire(controller->tx_request, &bus->tx);
        if (status != SF_OK) {
            release_channels(bus);
            return status;
        }
        bus->tx_held = true;
    }
    bus->hw = controller->hw;
    status = sf_spi_hw_open(bus->hw);
    if (status != SF_OK && config->dma) {
        release_channels(bus);
    }
    return status;
}

sf_err_t sf_spi_port_close(sf_spi_bus_handle_t bus)
{
    sf_err_t status = release_channels(bus);
    if (status == SF_OK) {
        sf_spi_hw_close(bus->hw);
    }
    return status;
}

sf_err_t sf_spi_port_transfer(sf_spi_bus_handle_t bus, const sf_spi_target_t *target,
                              const uint8_t *tx, uint8_t *rx, size_t size)
{
    if (!bus->dma) {
        sf_spi_hw_begin(bus->hw, target);
        return sf_spi_hw_finish(bus->hw, target, sf_spi_hw_poll(bus->hw, tx, rx, size));
    }

    /* Validate and arm both channels before asserting CS or clocking a byte. */
    sf_err_t status = sf_dma_start_rx(bus->rx, rx, size);
    if (status != SF_OK) {
        return status;
    }
    status = sf_dma_start_tx(bus->tx, tx, size);
    if (status != SF_OK) {
        sf_dma_cancel(bus->rx);
        return status;
    }
    sf_spi_hw_begin(bus->hw, target);
    sf_spi_hw_dma_requests(bus->hw, true);
    status = sf_dma_wait(bus->rx);
    if (status == SF_OK) {
        status = sf_dma_wait(bus->tx);
    }
    sf_spi_hw_dma_requests(bus->hw, false);
    if (status != SF_OK) {
        sf_dma_cancel(bus->tx);
        sf_dma_cancel(bus->rx);
    }
    return sf_spi_hw_finish(bus->hw, target, status);
}

bool sf_spi_port_active(sf_spi_bus_handle_t bus)
{
    uint32_t mask = sf_dma_irq_save();
    bool active = bus->pending.device != NULL;
    sf_dma_irq_restore(mask);
    return active;
}

/* Run from an interrupt or with interrupts masked. SPI and both DMA channels
 * use the same priority, so none can interrupt the others during cleanup. */
static sf_err_t finish_async(sf_spi_bus_handle_t bus, bool abort)
{
    sf_spi_hw_dma_requests(bus->hw, false);
    if (abort) {
        sf_dma_cancel(bus->tx);
        sf_dma_cancel(bus->rx);
    }
    sf_err_t result = sf_spi_hw_finish(bus->hw, &bus->pending.target, abort ? SF_ERR_IO : SF_OK);
    sf_spi_hw_error_irq(bus->hw, false);
    bus->pending = (sf_spi_pending_t){0};
    return result;
}

static void complete(sf_spi_bus_handle_t bus, bool failed)
{
    sf_dma_callback_t callback = bus->pending.callback;
    void *user = bus->pending.user;
    sf_err_t result = finish_async(bus, failed);
    callback(result == SF_OK ? SF_DMA_DONE : SF_DMA_ERROR, user);
}

void sf_spi_port_irq(sf_spi_bus_handle_t bus)
{
    /* A dropped byte can leave RX DMA short forever after TX has completed. */
    if (bus->pending.device && sf_spi_hw_has_error(bus->hw)) {
        complete(bus, true);
    }
}

enum { RX_DONE = 1, TX_DONE = 2 };

static void dma_event(sf_spi_bus_handle_t bus, unsigned direction, sf_dma_event_t event)
{
    sf_spi_pending_t *pending = &bus->pending;
    if (!pending->device) {
        return;
    }
    if (sf_spi_hw_has_error(bus->hw)) {
        event = SF_DMA_ERROR;
    }
    if (event != SF_DMA_ERROR) {
        if (pending->circular) {
            /* TX can lead by a FIFO. Only RX identifies a readable half. */
            if (direction == RX_DONE) {
                pending->callback(event, pending->user);
            }
            return;
        }
        pending->completed |= direction;
        if (pending->completed != (RX_DONE | TX_DONE)) {
            return;
        }
    }
    complete(bus, event == SF_DMA_ERROR);
}

static void rx_event(sf_dma_event_t event, void *user)
{
    dma_event(user, RX_DONE, event);
}

static void tx_event(sf_dma_event_t event, void *user)
{
    dma_event(user, TX_DONE, event);
}

sf_err_t sf_spi_port_start(const sf_spi_device_t *device, const sf_spi_target_t *target,
                           const void *tx, void *rx, size_t size, bool circular,
                           sf_dma_callback_t callback, void *user)
{
    sf_spi_bus_handle_t bus = device->bus;
    /* Publish the pair as one operation, including the rollback path. */
    uint32_t mask = sf_dma_irq_save();
    sf_err_t status = sf_dma_rx_async(bus->rx, rx, size, circular, rx_event, bus);
    if (status == SF_OK) {
        status = sf_dma_tx_async(bus->tx, tx, size, circular, tx_event, bus);
        if (status != SF_OK) {
            sf_dma_cancel(bus->rx);
        }
    }
    if (status == SF_OK) {
        bus->pending = (sf_spi_pending_t){
            .device = device,
            .target = *target,
            .callback = callback,
            .user = user,
            .circular = circular,
        };
        sf_spi_hw_error_irq(bus->hw, true);
        sf_spi_hw_begin(bus->hw, target);
        sf_spi_hw_dma_requests(bus->hw, true);
    }
    sf_dma_irq_restore(mask);
    return status;
}

sf_err_t sf_spi_port_stop(const sf_spi_device_t *device)
{
    sf_spi_bus_handle_t bus = device->bus;
    uint32_t mask = sf_dma_irq_save();
    sf_err_t status = SF_OK;
    if (bus->pending.device == device) {
        /* Explicit cancellation truncates any in-flight frame without an event. */
        finish_async(bus, true);
    } else if (bus->pending.device) {
        status = SF_ERR_BUSY;
    }
    sf_dma_irq_restore(mask);
    return status;
}
