#include "components/dma_probe/probe.h"
#include "components/cmsis/cm33.h"
#include "components/runtime/time.h"

void sf_dma_probe_delay_irqs(void)
{
    /* Leave the scheduler and tick running while both DMA flags accumulate. */
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (!NVIC_GetEnableIRQ(DMAC1_CH1_IRQn) || !NVIC_GetEnableIRQ(DMAC1_CH5_IRQn)) {
        __set_PRIMASK(mask);
        return;
    }
    NVIC_DisableIRQ(DMAC1_CH1_IRQn);
    NVIC_DisableIRQ(DMAC1_CH5_IRQn);
    __set_PRIMASK(mask);
    sf_sleep_ms(10);
    /* Restore both before either handler can cancel its peer. */
    __disable_irq();
    NVIC_EnableIRQ(DMAC1_CH1_IRQn);
    NVIC_EnableIRQ(DMAC1_CH5_IRQn);
    __set_PRIMASK(mask);
}

void sf_dma_probe_irq(sf_dma_event_t event, void *user)
{
    sf_dma_probe_t *probe = user;
    unsigned n = atomic_load(&probe->count);
    unsigned vector = __get_IPSR();
    bool valid = probe->uart_tc ? vector == 16 + USART1_IRQn
                                : vector == 16 + DMAC1_CH1_IRQn || vector == 16 + DMAC1_CH5_IRQn;
    if (!probe->half) {
        valid = valid && !n && event == (probe->expect_error ? SF_DMA_ERROR : SF_DMA_DONE);
    } else {
        valid = valid && event == (n % 2 ? SF_DMA_FULL : SF_DMA_HALF);
        if (probe->rx && (!probe->expected || !probe->period || probe->period % probe->half)) {
            valid = false;
        }
        if (valid && probe->rx) {
            const uint8_t *data = probe->rx + (n % 2) * probe->half;
            const uint8_t *expected = probe->expected + (n * probe->half) % probe->period;
            for (size_t i = 0; i < probe->half; ++i) {
                if (data[i] != expected[i]) {
                    valid = false;
                    break;
                }
            }
        }
    }
    if (!valid) {
        atomic_store(&probe->failed, true);
    }
    atomic_store(&probe->count, n + 1);
}

bool sf_dma_probe_wait(sf_dma_probe_t *probe, unsigned count, unsigned timeout_ms)
{
    for (unsigned ms = 0; ms < timeout_ms; ++ms) {
        if (atomic_load(&probe->count) >= count || atomic_load(&probe->failed)) {
            break;
        }
        sf_sleep_ms(1);
    }
    return atomic_load(&probe->count) >= count && !atomic_load(&probe->failed);
}

bool sf_dma_probe_stopped(sf_dma_probe_t *probe)
{
    unsigned count = atomic_load(&probe->count);
    sf_sleep_ms(5);
    return atomic_load(&probe->count) == count && !atomic_load(&probe->failed);
}
