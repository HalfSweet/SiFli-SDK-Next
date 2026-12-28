#include "components/dma/transfer.h"

/* GPDMA1 has a status word where the classic DMA2 has a burst register.
 * Use the SF57 GPDMA definitions and leave the low-power controller alone. */
static GPDMA_Channel_TypeDef *regs(unsigned channel)
{
    uintptr_t first = (uintptr_t)&hwp_gpdma1->CCR1;
    return (GPDMA_Channel_TypeDef *)(first + (channel - 1) * sizeof(GPDMA_Channel_TypeDef));
}

static void clear_flags(unsigned channel)
{
    WRITE_REG(hwp_gpdma1->IFCR, GPDMA_IFCR_CGIF1 << (4 * (channel - 1)));
    WRITE_REG(hwp_gpdma1->LIFCR, GPDMA_LIFCR_CLCIF1 << (channel - 1));
}

void sf_dma_port_enable(void)
{
    sf_clock_enable(SF_GATE_DMAC1);
}

bool sf_dma_port_available(unsigned channel)
{
    /* Only channels 1 and 2 have additional repeat and stride registers. */
    volatile uint32_t *lcr = &hwp_gpdma1->LCR1;
    if (channel != 1) {
        lcr = (volatile uint32_t *)((uintptr_t)&hwp_gpdma1->LCR2 + 4 * (channel - 2));
    }
    return !(READ_REG(regs(channel)->CCR) & GPDMA_CCR1_EN) &&
           !(READ_REG(*lcr) & (GPDMA_LCR1_START | GPDMA_LCR1_BUSY));
}

unsigned sf_dma_port_width(sf_dma_request_t request)
{
    return request >= SF_DMA_PTM1_RX0 ? 4 : 1;
}

void sf_dma_port_select(unsigned channel, sf_dma_request_t request)
{
    /* 57x GPDMA1 request mux. CSELR words are shared by four channels.
     * Read-modify-write only inside the allocator's critical section. */
    if (channel == 1) {
        WRITE_REG(hwp_gpdma1->CREPR1, 0);
        WRITE_REG(hwp_gpdma1->CINCR1, 0);
    } else if (channel == 2) {
        WRITE_REG(hwp_gpdma1->CREPR2, 0);
        WRITE_REG(hwp_gpdma1->CINCR2, 0);
    }
    if (request != SF_DMA_MEMORY) {
        volatile uint32_t *mux = channel <= 4 ? &hwp_gpdma1->CSELR1 : &hwp_gpdma1->CSELR2;
        unsigned shift = 8 * ((channel - 1) % 4);
        MODIFY_REG(*mux, GPDMA_CSELR1_C1S << shift, (uint32_t)endpoints[request].source << shift);
    }
}

sf_err_t sf_dma_port_start(unsigned channel, sf_dma_request_t request, void *dst, const void *src,
                           size_t size, sf_dma_mode_t mode)
{
    sf_err_t valid = check_transfer(channel, &dst, &src, size);
    if (valid != SF_OK) {
        return valid;
    }

    uint32_t config = GPDMA_CCR1_MINC;
    uintptr_t device = endpoints[request].data;
    if (request == SF_DMA_MEMORY) {
        config |= GPDMA_CCR1_MEM2MEM | GPDMA_CCR1_PINC;
        device = (uintptr_t)src;
    } else if (!dst) {
        config |= GPDMA_CCR1_DIR;
    } else if (!src) {
        /* Drain incoming data before refilling the transmit FIFO. */
        config |= 2u << GPDMA_CCR1_PL_Pos;
    }

    const unsigned width = sf_dma_port_width(request);
    if (width == 4) {
        config |= (2u << GPDMA_CCR1_PSIZE_Pos) | (2u << GPDMA_CCR1_MSIZE_Pos);
    }

    GPDMA_Channel_TypeDef *ch = regs(channel);
    clear_flags(channel);
    prepare_irq(channel, mode);
    config |= GPDMA_CCR1_TCIE | GPDMA_CCR1_TEIE;
    if (mode == DMA_RING) {
        config |= GPDMA_CCR1_CIRC | GPDMA_CCR1_HTIE;
    }
    WRITE_REG(ch->CCR, config);
    WRITE_REG(ch->CPAR, device);
    WRITE_REG(ch->CM0AR, (uintptr_t)(dst ? dst : src));
    WRITE_REG(ch->CNDTR, size / width);
    __DMB();
    WRITE_REG(ch->CCR, config | GPDMA_CCR1_EN);
    return SF_OK;
}

sf_err_t sf_dma_port_wait(unsigned channel)
{
    return wait_for_transfer(channel, &regs(channel)->CNDTR);
}

void sf_dma_port_listen(unsigned channel, bool on)
{
    listen(channel, on);
}

uint32_t sf_dma_port_remaining(unsigned channel)
{
    return READ_REG(regs(channel)->CNDTR);
}

uint32_t sf_dma_port_ack(unsigned channel)
{
    return ack_channel(channel, READ_REG(regs(channel)->CCR));
}

void sf_dma_port_stop(unsigned channel)
{
    NVIC_DisableIRQ(channel_irq(channel));
    GPDMA_Channel_TypeDef *ch = regs(channel);
    CLEAR_BIT(ch->CCR, GPDMA_CCR1_EN | GPDMA_CCR1_TCIE | GPDMA_CCR1_HTIE | GPDMA_CCR1_TEIE |
                           GPDMA_CCR1_CIRC);
    (void)READ_REG(ch->CCR);
    clear_flags(channel);
    __DSB();
    NVIC_ClearPendingIRQ(channel_irq(channel));
}
