#ifndef SF_DMA_H
#define SF_DMA_H

#include "components/driver/error.h"
#include "components/driver/event.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SF_DMA_MAX_SIZE 65535u

/* A lease belongs to one caller. Copies share the same lifetime. */
typedef struct {
    uint32_t token;
} sf_dma_channel_t;

typedef enum {
    SF_DMA_MEMORY,
    SF_DMA_SPI1_RX,
    SF_DMA_SPI1_TX,
    SF_DMA_UART1_RX,
    SF_DMA_UART1_TX,
    SF_DMA_SPI2_RX,
    SF_DMA_SPI2_TX,
    SF_DMA_UART2_RX,
    SF_DMA_UART2_TX,
    SF_DMA_UART3_RX,
    SF_DMA_UART3_TX,
    /* SF32LB57. RX is the input FIFO and TX the output FIFO of PTM core 0. Add n for
     * core n. These FIFOs hold words, so buffers and sizes are multiples of four. */
    SF_DMA_PTM1_RX0,
    SF_DMA_PTM1_TX0 = SF_DMA_PTM1_RX0 + 4,
    SF_DMA_PTM1_TX3 = SF_DMA_PTM1_TX0 + 3,
    /* The FIFOs of the audio processor hold words too. TX fills playback channel 0,
     * and RX empties capture channel 0. Add n for channel n. */
    SF_DMA_AUDPRC_TX0,
    SF_DMA_AUDPRC_TX3 = SF_DMA_AUDPRC_TX0 + 3,
    SF_DMA_AUDPRC_RX0,
    SF_DMA_AUDPRC_RX1,
} sf_dma_request_t;

/* Initialize once before publishing the pool. Bit 0 grants channel 1.
 * The product supplies the mask from its exclusive DMA resource claims. */
sf_err_t sf_dma_init(uint32_t channel_mask);
/* SF_ERR_NOT_SUPPORTED for a request that the chip does not have. */
sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *out);
sf_err_t sf_dma_release(sf_dma_channel_t channel);

/* The client owns the peripheral and its request-enable bits. Start RX before
 * TX for duplex operation. Retain buffers until wait or cancel returns.
 * Only one task may operate on a given lease. Different leases can run together.
 * Under an RTOS, wait sleeps until the channel interrupt. It polls on bare metal,
 * before the scheduler starts and with interrupts masked. A transfer without any
 * progress for at least 40 ms ends with SF_ERR_TIMEOUT. */
sf_err_t sf_dma_start_rx(sf_dma_channel_t channel, void *data, size_t size);
sf_err_t sf_dma_start_tx(sf_dma_channel_t channel, const void *data, size_t size);
sf_err_t sf_dma_start_copy(sf_dma_channel_t channel, void *dst, const void *src, size_t size);
sf_err_t sf_dma_wait(sf_dma_channel_t channel);
sf_err_t sf_dma_cancel(sf_dma_channel_t channel);

/* Nonblocking. Successful one-shot requests signal DONE or ERROR once.
 * Circular RX/TX requires an even number of bytes or words. It alternates
 * HALF and FULL until an error or an explicit sf_dma_cancel. Do not use
 * sf_dma_wait for interrupt transfers. Release an idle lease after use. */
sf_err_t sf_dma_copy_async(sf_dma_channel_t channel, void *dst, const void *src, size_t size,
                           sf_dma_callback_t cb, void *user);
sf_err_t sf_dma_rx_async(sf_dma_channel_t channel, void *dst, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user);
sf_err_t sf_dma_tx_async(sf_dma_channel_t channel, const void *src, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user);

/* Bytes that are left of a running transfer, or of the current pass through a ring.
 * Zero for an idle lease. Any context. */
size_t sf_dma_remaining(sf_dma_channel_t channel);

/* Synchronous convenience operation. The source and destination may not overlap. */
sf_err_t sf_dma_copy(void *dst, const void *src, size_t size);

#ifdef __cplusplus
}
#endif
#endif
