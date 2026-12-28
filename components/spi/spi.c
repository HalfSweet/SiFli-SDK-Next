#include "components/spi/spi.h"
#include "components/clock/clock.h"
#include "components/spi/clock.h"

enum {
    PERIPHERAL_HZ = 48000000,
    ERRORS = SPI_STATUS_ROR | SPI_STATUS_TUR | SPI_STATUS_BCE,
    BYTE_POLLS = 50000,
    DRAIN_POLLS = 512,
};

static void set_cs(const sf_spi_target_t *target, bool selected)
{
    if (target->cs.set) {
        target->cs.set(target->cs.context, selected);
    }
}

sf_err_t sf_spi_target_init(sf_spi_target_t *target, bool loopback, uint32_t clock_hz, uint8_t mode,
                            sf_spi_cs_t cs)
{
    if (!target || !clock_hz || mode > 3 || (loopback ? (cs.set || cs.context) : !cs.set)) {
        return SF_ERR_INVALID_ARG;
    }
    const uint32_t divider = 1 + (PERIPHERAL_HZ - 1) / clock_hz;
    if (clock_hz > PERIPHERAL_HZ / 2 || divider > 127) {
        return SF_ERR_NOT_SUPPORTED;
    }
    *target = (sf_spi_target_t){.mode = mode, .divider = divider, .loopback = loopback, .cs = cs};
    return SF_OK;
}

/* SSE takes up to eight serial clocks to reach the serial clock domain and the idle
 * level of the pad. A shorter pulse is lost, and the controller then never clocks a
 * frame. Wait for at least 16 clocks. A status read takes at least six HCLK cycles. */
static void settle(const sf_spi_hw_t *hw, const sf_spi_target_t *target)
{
    const uint32_t hclk_khz = sf_clock_get_hz(SF_CLOCK_HCLK) / 1000;
    for (uint32_t left = 2 + 3 * target->divider * hclk_khz / (PERIPHERAL_HZ / 1000); left;
         --left) {
        (void)ll_spi_get_status(hw->regs);
    }
}

void sf_spi_hw_begin(const sf_spi_hw_t *hw, const sf_spi_target_t *target)
{
    const ll_spi_protocol_config_t protocol = {
        .clock_polarity = target->mode & 2 ? LL_SPI_CPOL_HIGH : LL_SPI_CPOL_LOW,
        .clock_phase = target->mode & 1 ? LL_SPI_CPHA_2EDGE : LL_SPI_CPHA_1EDGE,
    };
    const ll_spi_frame_config_t frame = {.data_width = LL_SPI_DATAWIDTH_8BIT};
    sf_spi_clock_start(hw->regs, target->divider);
    ll_spi_config_protocol(hw->regs, &protocol);
    ll_spi_config_frame(hw->regs, &frame);
    ll_spi_set_loopback(hw->regs, target->loopback);
    /* Drive the idle polarity before asserting the external CS. */
    ll_spi_enable(hw->regs);
    settle(hw, target);
    set_cs(target, true);
}

bool sf_spi_hw_has_error(const sf_spi_hw_t *hw)
{
    return (ll_spi_get_status(hw->regs) & ERRORS) != 0;
}

void sf_spi_hw_error_irq(const sf_spi_hw_t *hw, bool enable)
{
    /* TIM/RIM mask errors, whereas EBCEI enables its source. Keep FIFO
     * threshold IRQs off. Clear the peripheral before clearing the NVIC. */
    NVIC_DisableIRQ(hw->irq);
    WRITE_REG(hw->regs->INTE, SPI_INTE_TIM | SPI_INTE_RIM);
    ll_spi_clear_flag_ror(hw->regs);
    ll_spi_clear_flag_tur(hw->regs);
    ll_spi_clear_flag_bce(hw->regs);
    __DSB();
    NVIC_ClearPendingIRQ(hw->irq);
    if (enable) {
        NVIC_SetPriority(hw->irq, 5);
        WRITE_REG(hw->regs->INTE, SPI_INTE_EBCEI);
        NVIC_EnableIRQ(hw->irq);
    }
}

static sf_err_t wait_for(const sf_spi_hw_t *hw, uint32_t mask, uint32_t value, uint32_t limit)
{
    for (uint32_t left = limit; left; --left) {
        uint32_t status = ll_spi_get_status(hw->regs);
        if (status & ERRORS) {
            return SF_ERR_IO;
        }
        if ((status & mask) == value) {
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}

sf_err_t sf_spi_hw_poll(const sf_spi_hw_t *hw, const uint8_t *tx, uint8_t *rx, size_t size)
{
    /* Limit outstanding frames to one. A preempted task cannot overflow RX. */
    for (size_t i = 0; i < size; ++i) {
        sf_err_t status = wait_for(hw, SPI_STATUS_TNF, SPI_STATUS_TNF, BYTE_POLLS);
        if (status != SF_OK) {
            return status;
        }
        ll_spi_transmit_data32(hw->regs, tx ? tx[i] : 0xffu);
        status = wait_for(hw, SPI_STATUS_RNE, SPI_STATUS_RNE, BYTE_POLLS);
        if (status != SF_OK) {
            return status;
        }
        uint8_t byte = (uint8_t)ll_spi_receive_data32(hw->regs);
        if (rx) {
            rx[i] = byte;
        }
    }
    return SF_OK;
}

void sf_spi_hw_dma_requests(const sf_spi_hw_t *hw, bool enable)
{
    /* Hold off TX when RX fills, including during DMA arbitration delays. */
    const uint32_t requests =
        SPI_FIFO_CTRL_RSRE | SPI_FIFO_CTRL_TSRE | SPI_FIFO_CTRL_RXFIFO_AUTO_FULL_CTRL;
    MODIFY_REG(hw->regs->FIFO_CTRL, requests, enable ? requests : 0);
}

sf_err_t sf_spi_hw_finish(const sf_spi_hw_t *hw, const sf_spi_target_t *target, sf_err_t result)
{
    if (result == SF_OK) {
        /* RX has already consumed the last byte. Only the final clock edge
         * and busy flag can lag, including on the interrupt completion path. */
        result = wait_for(hw, SPI_STATUS_BSY | SPI_STATUS_TFL | SPI_STATUS_RNE, 0, DRAIN_POLLS);
    }
    set_cs(target, false);
    ll_spi_disable(hw->regs);
    settle(hw, target);
    if (result != SF_OK) {
        sf_clock_reset(hw->gate);
    }
    return result;
}
