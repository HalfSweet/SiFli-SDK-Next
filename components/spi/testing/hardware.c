#include "components/clock/clock.h"
#include "components/spi/clock.h"
#include "ll_spi.h"
#include <stdlib.h>

struct fake_spi fake_spi, fake_spi2;
const sf_spi_hw_t sf_spi_hw1 = {.regs = &fake_spi, .irq = SPI1_IRQn, .gate = SF_GATE_SPI1};
const sf_spi_hw_t sf_spi_hw2 = {.regs = &fake_spi2, .irq = SPI2_IRQn, .gate = SF_GATE_SPI2};

sf_err_t sf_spi_hw_open(const sf_spi_hw_t *hw)
{
    if (hw->regs->busy) {
        return SF_ERR_BUSY;
    }
    *hw->regs = (struct fake_spi){.status = SPI_STATUS_TNF, .selected = -1};
    return SF_OK;
}

void sf_spi_hw_close(const sf_spi_hw_t *hw)
{
    ll_spi_disable(hw->regs);
    sf_spi_clock_stop(hw->regs);
}

void sf_clock_reset(sf_gate_t gate)
{
    struct fake_spi *regs = gate == SF_GATE_SPI1 ? &fake_spi : &fake_spi2;
    ++regs->resets;
    regs->status = SPI_STATUS_TNF;
    regs->FIFO_CTRL = 0;
}

uint32_t sf_clock_get_hz(sf_clock_id_t id)
{
    (void)id;
    return 48000000;
}

/* The controller misses SSE changes that follow each other too fast. */
void fake_set_sse(struct fake_spi *spi, bool enabled)
{
    if (enabled != spi->enabled) {
        if (enabled && spi->settling) {
            abort();
        }
        spi->settling = spi->divider;
    }
    spi->enabled = enabled;
}

void fake_set_cs(void *context, bool selected)
{
    const struct fake_cs *cs = context;
    struct fake_spi *spi = cs->spi;
    const int line = cs->line;
    ++spi->cs_writes;
    if (selected) {
        if (spi->selected != -1 || spi->loopback || !spi->enabled || spi->FIFO_CTRL ||
            spi->settling) {
            abort();
        }
        ++spi->assertions;
        spi->selected = line;
    } else {
        if (spi->selected != -1 && (spi->selected != line || !spi->enabled || spi->FIFO_CTRL)) {
            abort();
        }
        spi->selected = -1;
    }
}

void ll_spi_transmit_data32(struct fake_spi *spi, uint32_t value)
{
    if (!(spi->CLK_CTRL & SPI_CLK_CTRL_CLK_SSP_EN) || !spi->enabled || spi->width != 8 ||
        (spi->status & SPI_STATUS_RNE) || (!spi->loopback && spi->selected < 0) || spi->settling) {
        abort();
    }
    ++spi->writes;
    spi->data = (uint8_t)value;
    if (!spi->suppress_rx) {
        spi->status |= SPI_STATUS_RNE;
    }
    if (spi->on_write) {
        spi->on_write();
    }
}

uint32_t ll_spi_receive_data32(struct fake_spi *spi)
{
    spi->status &= ~SPI_STATUS_RNE;
    return spi->data;
}
