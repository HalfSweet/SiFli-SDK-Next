#ifndef SF_SPI_MASTER_PORT_H
#define SF_SPI_MASTER_PORT_H

#include "components/spi_master/spi_master.h"
#include "components/driver/port.h"
#include "components/dma/dma.h"
#include "components/spi/spi.h"

struct sf_spi_controller {
    const sf_spi_hw_t *hw;
    sf_spi_bus_handle_t bus;
    sf_dma_request_t rx_request;
    sf_dma_request_t tx_request;
    uint8_t number;
};

typedef struct {
    const sf_spi_device_t *device;
    sf_spi_target_t target;
    sf_dma_callback_t callback;
    void *user;
    bool circular;
    uint8_t completed;
} sf_spi_pending_t;

struct sf_spi_bus {
    sf_driver_port_t port;
    const sf_spi_hw_t *hw;
    bool loopback;
    bool dma;
    bool closing;
    bool rx_held;
    bool tx_held;
    sf_dma_channel_t rx;
    sf_dma_channel_t tx;
    sf_spi_pending_t pending;
};

sf_err_t sf_spi_port_open(const sf_spi_controller_t *controller, const sf_spi_bus_config_t *config);
sf_err_t sf_spi_port_close(sf_spi_bus_handle_t bus);
sf_err_t sf_spi_port_transfer(sf_spi_bus_handle_t bus, const sf_spi_target_t *target,
                              const uint8_t *tx, uint8_t *rx, size_t size);
bool sf_spi_port_active(sf_spi_bus_handle_t bus);
sf_err_t sf_spi_port_start(const sf_spi_device_t *device, const sf_spi_target_t *target,
                           const void *tx, void *rx, size_t size, bool circular,
                           sf_dma_callback_t callback, void *user);
sf_err_t sf_spi_port_stop(const sf_spi_device_t *device);
void sf_spi_port_irq(sf_spi_bus_handle_t bus);

#endif
