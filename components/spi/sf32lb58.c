#include "components/spi/clock.h"

/* SF32LB58 keeps the divider and clock select in CLK_CTRL without a separate SSP gate bit. */
void sf_spi_clock_start(SPI_TypeDef *regs, uint8_t divider)
{
    const ll_spi_clock_config_t clock = {.clk_div = divider};
    ll_spi_config_clock(regs, &clock);
}

void sf_spi_clock_stop(SPI_TypeDef *regs)
{
    (void)regs;
}
