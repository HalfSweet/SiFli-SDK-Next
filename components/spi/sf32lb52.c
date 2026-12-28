#include "components/spi/clock.h"

/* SF32LB52 keeps the divider and SSP clock gate in CLK_CTRL. The divider can change
 * only while the clock is off. */
void sf_spi_clock_start(SPI_TypeDef *regs, uint8_t divider)
{
    const ll_spi_clock_config_t clock = {.clk_div = divider};
    sf_spi_clock_stop(regs);
    ll_spi_config_clock(regs, &clock);
}

void sf_spi_clock_stop(SPI_TypeDef *regs)
{
    CLEAR_BIT(regs->CLK_CTRL, SPI_CLK_CTRL_CLK_SSP_EN);
}
