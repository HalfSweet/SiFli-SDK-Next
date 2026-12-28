#ifndef TEST_LL_SPI_H
#define TEST_LL_SPI_H

#include <stdbool.h>
#include <stdint.h>

/* Exercise the actual controller loops with a one-entry, looped-back FIFO. */
enum {
    LL_SPI_CPOL_HIGH = 1,
    LL_SPI_CPOL_LOW = 0,
    LL_SPI_CPHA_1EDGE = 0,
    LL_SPI_CPHA_2EDGE = 1,
    LL_SPI_DATAWIDTH_8BIT = 8,
    SPI_STATUS_BSY = 1,
    SPI_STATUS_TNF = 2,
    SPI_STATUS_RNE = 4,
    SPI_STATUS_TFL = 8,
    SPI_STATUS_BCE = 16,
    SPI_STATUS_TUR = 32,
    SPI_STATUS_ROR = 64,
    SPI_FIFO_CTRL_RSRE = 1,
    SPI_FIFO_CTRL_TSRE = 2,
    SPI_FIFO_CTRL_RXFIFO_AUTO_FULL_CTRL = 4,
    SPI1_IRQn = 60,
    SPI2_IRQn = 75,
    SPI_CLK_CTRL_CLK_SSP_EN = 1u << 8,
    SPI_INTE_TIM = 32,
    SPI_INTE_RIM = 16,
    SPI_INTE_EBCEI = 64,
};

typedef struct {
    uint32_t clk_div;
} ll_spi_clock_config_t;
typedef struct {
    uint32_t clock_polarity, clock_phase;
} ll_spi_protocol_config_t;
typedef struct {
    uint32_t data_width;
} ll_spi_frame_config_t;

extern struct fake_spi {
    uint32_t FIFO_CTRL, INTE, CLK_CTRL;
    unsigned irq_priority;
    bool irq_enabled, irq_pending;
    uint32_t status, divider, mode, width;
    bool enabled, loopback, suppress_rx, busy;
    uint8_t data;
    unsigned writes, resets, cs_writes, assertions;
    int selected;
    void (*on_write)(void);
    unsigned settling; /* Status reads left until the controller has seen SSE. */
} fake_spi, fake_spi2;

typedef struct fake_spi SPI_TypeDef;
typedef int IRQn_Type;

struct fake_cs {
    struct fake_spi *spi;
    int line;
};

static inline struct fake_spi *fake_irq(IRQn_Type irq)
{
    return irq == SPI1_IRQn ? &fake_spi : &fake_spi2;
}

#define CLEAR_BIT(reg, mask)          ((reg) &= ~(mask))
#define WRITE_REG(reg, value)         ((reg) = (value))
#define ll_spi_clear_flag_ror(spi)    ((spi)->status &= ~SPI_STATUS_ROR)
#define ll_spi_clear_flag_tur(spi)    ((spi)->status &= ~SPI_STATUS_TUR)
#define ll_spi_clear_flag_bce(spi)    ((spi)->status &= ~SPI_STATUS_BCE)
#define __DSB()                       ((void)0)
#define NVIC_DisableIRQ(irq)          (fake_irq(irq)->irq_enabled = false)
#define NVIC_ClearPendingIRQ(irq)     (fake_irq(irq)->irq_pending = false)
#define NVIC_SetPriority(irq, value)  (fake_irq(irq)->irq_priority = (value))
#define NVIC_EnableIRQ(irq)           (fake_irq(irq)->irq_enabled = true)
#define MODIFY_REG(reg, mask, value)  ((reg) = ((reg) & ~(mask)) | (value))
#define ll_spi_enable_clock(spi)      ((spi)->CLK_CTRL |= SPI_CLK_CTRL_CLK_SSP_EN)
#define ll_spi_disable_clock(spi)     ((spi)->CLK_CTRL &= ~SPI_CLK_CTRL_CLK_SSP_EN)
#define ll_spi_enable(spi)            fake_set_sse(spi, true)
#define ll_spi_disable(spi)           fake_set_sse(spi, false)
#define ll_spi_set_loopback(spi, on)  ((spi)->loopback = (on))
#define ll_spi_config_clock(spi, cfg) (ll_spi_enable_clock(spi), (spi)->divider = (cfg)->clk_div)
#define ll_spi_config_protocol(spi, cfg)                                                           \
    ((spi)->mode = (cfg)->clock_phase + 2 * (cfg)->clock_polarity)
#define ll_spi_config_frame(spi, cfg) ((spi)->width = (cfg)->data_width)
#define ll_spi_get_status(spi)        ((spi)->settling -= (spi)->settling != 0, (spi)->status)

void fake_set_sse(struct fake_spi *spi, bool enabled);
void fake_set_cs(void *context, bool selected);
void ll_spi_transmit_data32(struct fake_spi *spi, uint32_t value);
uint32_t ll_spi_receive_data32(struct fake_spi *spi);

#endif
