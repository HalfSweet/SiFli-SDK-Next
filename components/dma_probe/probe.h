#ifndef SF_DMA_PROBE_H
#define SF_DMA_PROBE_H

#include "components/driver/event.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Board-test instrumentation. Only the ISR writes count and failed. For
 * circular RX compare each completed half against a repeating test stream. */
typedef struct {
    atomic_uint count;
    atomic_bool failed;
    bool uart_tc;
    bool expect_error;
    size_t half;
    const uint8_t *rx;
    const uint8_t *expected;
    size_t period;
} sf_dma_probe_t;

/* Force a missed ring boundary on DMA1 channels 1 and 5. */
void sf_dma_probe_delay_irqs(void);
void sf_dma_probe_irq(sf_dma_event_t event, void *user);
bool sf_dma_probe_wait(sf_dma_probe_t *probe, unsigned count, unsigned timeout_ms);
bool sf_dma_probe_stopped(sf_dma_probe_t *probe);

#endif
