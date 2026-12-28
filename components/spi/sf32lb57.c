#include "components/spi/clock.h"

/* SF32LB57 moves the SSP clock controls into TOP_CTRL. The divider can change only
 * while the clock is off. */
void sf_spi_clock_start(SPI_TypeDef *regs, uint8_t divider)
{
    const ll_spi_clock_config_t clock = {.clk_div = divider};
    ll_spi_disable_clock(regs);
    ll_spi_config_clock(regs, &clock);
}

void sf_spi_clock_stop(SPI_TypeDef *regs)
{
    ll_spi_disable_clock(regs);
}
