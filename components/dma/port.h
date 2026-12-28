#ifndef SF_DMA_PORT_H
#define SF_DMA_PORT_H

#include "components/dma/dma.h"
#include <stdbool.h>

/* The pool serializes channel selection. The lease owner programs its own
 * channel, waits and cancels without blocking unrelated controllers. Channels
 * are numbered 1..8. Null src or dst selects a fixed peripheral endpoint. */
typedef enum {
    /* The owner sleeps or polls. NVIC stays off until sf_dma_port_listen. */
    DMA_WAIT,
    DMA_ONCE,
    DMA_RING,
} sf_dma_mode_t;
enum { DMA_TC = 2, DMA_HT = 4, DMA_TE = 8 };

void sf_dma_port_enable(void);
bool sf_dma_port_available(unsigned channel);
/* Bytes of one access to the peripheral, or 0 without such a request. */
unsigned sf_dma_port_width(sf_dma_request_t request);
void sf_dma_port_select(unsigned channel, sf_dma_request_t request);
sf_err_t sf_dma_port_start(unsigned channel, sf_dma_request_t request, void *dst, const void *src,
                           size_t size, sf_dma_mode_t mode);
/* Poll for the final flags. Bounded by consecutive idle time. */
sf_err_t sf_dma_port_wait(unsigned channel);
/* Unmask or mask the vector of a DMA_WAIT transfer. A completion that arrived
 * while it was masked stays pending and fires at once. */
void sf_dma_port_listen(unsigned channel, bool on);
/* Counts elements of sf_dma_port_width() bytes. */
uint32_t sf_dma_port_remaining(unsigned channel);
uint32_t sf_dma_port_ack(unsigned channel);
void sf_dma_port_stop(unsigned channel);

#endif
