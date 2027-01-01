#ifndef SF_DMA_TRANSFER_H
#define SF_DMA_TRANSFER_H

#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/dma/port.h"
#include "components/memory/regions.h"
#include "register.h"

/* SiFli-SDK 32afb7f63, customer/boards/include/config/sf32lb{52,57}x/dma_config.h.
 * Both HCPU request muxes use the same sources. Each LL register map supplies
 * the corresponding endpoints. Full-duplex SPI shares its DATA register. */
typedef struct {
    uint8_t source;
    uintptr_t data;
} dma_endpoint_t;

static const dma_endpoint_t endpoints[] = {
    [SF_DMA_SPI1_RX] = {29, (uintptr_t)&hwp_spi1->DATA},
    [SF_DMA_SPI1_TX] = {28, (uintptr_t)&hwp_spi1->DATA},
    [SF_DMA_SPI2_RX] = {31, (uintptr_t)&hwp_spi2->DATA},
    [SF_DMA_SPI2_TX] = {30, (uintptr_t)&hwp_spi2->DATA},
    [SF_DMA_UART1_RX] = {5, (uintptr_t)&hwp_usart1->RDR},
    [SF_DMA_UART1_TX] = {4, (uintptr_t)&hwp_usart1->TDR},
    [SF_DMA_UART2_RX] = {7, (uintptr_t)&hwp_usart2->RDR},
    [SF_DMA_UART2_TX] = {6, (uintptr_t)&hwp_usart2->TDR},
    [SF_DMA_UART3_RX] = {27, (uintptr_t)&hwp_usart3->RDR},
    [SF_DMA_UART3_TX] = {26, (uintptr_t)&hwp_usart3->TDR},
#ifdef PTM1_BASE
    [SF_DMA_PTM1_RX0] = {72, (uintptr_t)&hwp_ptm1->IFIFO0},
    [SF_DMA_PTM1_RX0 + 1] = {73, (uintptr_t)&hwp_ptm1->IFIFO1},
    [SF_DMA_PTM1_RX0 + 2] = {74, (uintptr_t)&hwp_ptm1->IFIFO2},
    [SF_DMA_PTM1_RX0 + 3] = {75, (uintptr_t)&hwp_ptm1->IFIFO3},
    [SF_DMA_PTM1_TX0] = {64, (uintptr_t)&hwp_ptm1->OFIFO0},
    [SF_DMA_PTM1_TX0 + 1] = {65, (uintptr_t)&hwp_ptm1->OFIFO1},
    [SF_DMA_PTM1_TX0 + 2] = {66, (uintptr_t)&hwp_ptm1->OFIFO2},
    [SF_DMA_PTM1_TX0 + 3] = {67, (uintptr_t)&hwp_ptm1->OFIFO3},
#endif
    [SF_DMA_AUDPRC_TX0] = {51, (uintptr_t)&hwp_audprc->TX_CH0_ENTRY},
    [SF_DMA_AUDPRC_TX0 + 1] = {50, (uintptr_t)&hwp_audprc->TX_CH1_ENTRY},
    [SF_DMA_AUDPRC_TX0 + 2] = {49, (uintptr_t)&hwp_audprc->TX_CH2_ENTRY},
    [SF_DMA_AUDPRC_TX0 + 3] = {48, (uintptr_t)&hwp_audprc->TX_CH3_ENTRY},
    [SF_DMA_AUDPRC_RX0] = {53, (uintptr_t)&hwp_audprc->RX_CH0_ENTRY},
    [SF_DMA_AUDPRC_RX1] = {52, (uintptr_t)&hwp_audprc->RX_CH1_ENTRY},
};

/* Replace the granted CPU pointers with the addresses the controller drives. */
static inline sf_err_t check_transfer(unsigned channel, void **dst, const void **src, size_t size)
{
    void *to = (void *)sf_mem_master_address(SF_MEM_MASTER_GPDMA1, *dst, size, true);
    const void *from = (const void *)sf_mem_master_address(SF_MEM_MASTER_GPDMA1, *src, size, false);
    if ((*dst && !to) || (*src && !from)) {
        return SF_ERR_INVALID_ARG;
    }
    *dst = to;
    *src = from;
    return sf_dma_port_available(channel) ? SF_OK : SF_ERR_BUSY;
}

static inline IRQn_Type channel_irq(unsigned channel)
{
    return (IRQn_Type)(DMAC1_CH1_IRQn + channel - 1u);
}

static inline void prepare_irq(unsigned channel, sf_dma_mode_t mode)
{
    IRQn_Type irq = channel_irq(channel);
    NVIC_ClearPendingIRQ(irq);
    NVIC_SetPriority(irq, 5);
    if (mode != DMA_WAIT) {
        NVIC_EnableIRQ(irq);
    }
}

static inline void listen(unsigned channel, bool on)
{
    if (on) {
        NVIC_EnableIRQ(channel_irq(channel));
    } else {
        NVIC_DisableIRQ(channel_irq(channel));
    }
}

/* The two controllers have identical four-bit ISR/IFCR flag groups. The
 * count register and enable bits come from the selected family's channel. */
static inline sf_err_t wait_for_transfer(unsigned channel, const volatile uint32_t *count)
{
    unsigned shift = 4 * (channel - 1);
    uint32_t remaining = *count;
    /* Two bus reads take well over ten HCLK cycles, so this is at least 40 ms
     * at any clock. */
    const uint32_t idle_polls = SF_CLOCK_HCLK_MAX_HZ / 240;
    for (uint32_t left = idle_polls; left; --left) {
        uint32_t flags = READ_REG(hwp_dmac1->ISR) >> shift;
        if (flags & DMA_TE) {
            return SF_ERR_IO;
        }
        if (flags & DMA_TC) {
            return SF_OK;
        }
        /* Bound consecutive idle polls independently of the transfer size. */
        uint32_t next = *count;
        if (next < remaining) {
            remaining = next;
            left = idle_polls;
        }
    }
    return SF_ERR_TIMEOUT;
}

static inline uint32_t ack_channel(unsigned channel, uint32_t control)
{
    /* Ignore a one-shot HT flag when HTIE is clear. Preserve any unobserved events. */
    unsigned shift = 4 * (channel - 1);
    uint32_t enabled = control & (DMA_TC | DMA_HT | DMA_TE);
    uint32_t flags = (READ_REG(hwp_dmac1->ISR) >> shift) & enabled;
    WRITE_REG(hwp_dmac1->IFCR, flags << shift);
    __DSB();
    /* A second boundary before acknowledgement invalidates the completed half. */
    if (flags && (enabled & DMA_HT) && ((READ_REG(hwp_dmac1->ISR) >> shift) & enabled)) {
        return DMA_TE;
    }
    return flags;
}

#endif
