#include "components/spi/clock.h"

const sf_spi_hw_t sf_spi_hw1 = {hwp_spi1, SPI1_IRQn, SF_GATE_SPI1};
const sf_spi_hw_t sf_spi_hw2 = {hwp_spi2, SPI2_IRQn, SF_GATE_SPI2};

sf_err_t sf_spi_hw_open(const sf_spi_hw_t *hw)
{
    if (!hw) {
        return SF_ERR_INVALID_ARG;
    }
    sf_clock_enable(hw->gate);
    sf_clock_reset(hw->gate);
    return SF_OK;
}

void sf_spi_hw_close(const sf_spi_hw_t *hw)
{
    ll_spi_disable(hw->regs);
    sf_spi_clock_stop(hw->regs);
    sf_clock_disable(hw->gate);
}
