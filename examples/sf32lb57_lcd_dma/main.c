#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stdatomic.h>

extern const uint32_t app_dma_channels;
static uint8_t source[1025], first[1025], second[1025];

static atomic_uint irq;

static void completed(sf_dma_event_t event, void *user)
{
    unsigned exception = __get_IPSR();
    atomic_store(&irq, event == SF_DMA_DONE && user == first ? exception : UINT32_MAX);
}

static bool test_interrupt(void)
{
    sf_dma_channel_t lease;
    if (sf_dma_acquire(SF_DMA_MEMORY, &lease) != SF_OK) {
        return false;
    }
    for (size_t i = 0; i < sizeof(first); ++i) {
        first[i] = 0;
    }
    if (sf_dma_copy_async(lease, first, source, sizeof(first), completed, first) != SF_OK) {
        sf_dma_release(lease);
        return false;
    }
    for (unsigned ms = 0; ms < 100 && !atomic_load(&irq); ++ms) {
        sf_sleep_ms(1);
    }
    unsigned vector = atomic_load(&irq);
    sf_dma_cancel(lease);
    if (sf_dma_release(lease) != SF_OK || vector < 16 + DMAC1_CH1_IRQn ||
        vector > 16 + DMAC1_CH8_IRQn) {
        return false;
    }
    for (size_t i = 0; i < sizeof(first); ++i) {
        if (first[i] != source[i]) {
            return false;
        }
    }
    return true;
}

int sf_app_main(void)
{
    for (unsigned i = 0; i < sizeof(source); ++i) {
        source[i] = (uint8_t)(i * 37 + 11);
    }
    sf_dma_channel_t a, b, extra;
    if (sf_dma_init(app_dma_channels) != SF_OK || sf_dma_acquire(SF_DMA_MEMORY, &a) != SF_OK ||
        sf_dma_acquire(SF_DMA_MEMORY, &b) != SF_OK ||
        sf_dma_acquire(SF_DMA_MEMORY, &extra) != SF_ERR_BUSY) {
        sf_log_write("DMA pool failure\n");
        return 1;
    }
    if (sf_dma_start_copy(a, first, source, sizeof(source)) != SF_OK ||
        sf_dma_start_copy(b, second, source, sizeof(source)) != SF_OK ||
        sf_dma_release(a) != SF_ERR_BUSY || sf_dma_wait(a) != SF_OK || sf_dma_wait(b) != SF_OK ||
        sf_dma_release(a) != SF_OK || sf_dma_release(b) != SF_OK) {
        sf_dma_cancel(a);
        sf_dma_cancel(b);
        sf_log_write("DMA transfer failure\n");
        return 1;
    }
    for (unsigned i = 0; i < sizeof(source); ++i) {
        if (first[i] != source[i] || second[i] != source[i]) {
            sf_log_write("DMA data mismatch\n");
            return 1;
        }
    }
    if (sf_dma_copy(first + 1, second + 2, 511) != SF_OK) {
        return 1;
    }
    for (unsigned i = 0; i < 511; ++i) {
        if (first[i + 1] != source[i + 2]) {
            return 1;
        }
    }
    sf_log_write("GPDMA1 PASS 2 x 1025 bytes + 511 unaligned\n");
    if (!test_interrupt()) {
        sf_log_write("GPDMA1 IRQ failure\n");
        return 1;
    }
    sf_log_write("GPDMA1 IRQ PASS 1025 bytes\n");
    return 0;
}
