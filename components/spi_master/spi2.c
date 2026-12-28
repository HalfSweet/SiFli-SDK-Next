#include "components/spi_master/port.h"

static struct sf_spi_bus bus;
const sf_spi_controller_t sf_spi2 = {
    .hw = &sf_spi_hw2,
    .bus = &bus,
    .rx_request = SF_DMA_SPI2_RX,
    .tx_request = SF_DMA_SPI2_TX,
    .number = 2,
};

void SPI2_IRQHandler(void)
{
    sf_spi_port_irq(&bus);
}
