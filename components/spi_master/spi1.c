#include "components/spi_master/port.h"

static struct sf_spi_bus bus;
const sf_spi_controller_t sf_spi1 = {
    .hw = &sf_spi_hw1,
    .bus = &bus,
    .rx_request = SF_DMA_SPI1_RX,
    .tx_request = SF_DMA_SPI1_TX,
    .number = 1,
};

void SPI1_IRQHandler(void)
{
    sf_spi_port_irq(&bus);
}
