#ifndef SF_SPI_CLOCK_H
#define SF_SPI_CLOCK_H

#include "components/clock/gate.h"
#include "components/spi/spi.h"
#include "ll_spi.h"

struct sf_spi_hw {
    SPI_TypeDef *regs;
    IRQn_Type irq;
    sf_gate_t gate;
};

void sf_spi_clock_start(SPI_TypeDef *regs, uint8_t divider);
void sf_spi_clock_stop(SPI_TypeDef *regs);

#endif
