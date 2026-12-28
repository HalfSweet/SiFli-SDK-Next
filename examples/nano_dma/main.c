/* No external wiring. Inspect sf_exit_status after both SRAM copies complete. */
#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stdatomic.h>
#include <string.h>

extern const uint32_t app_dma_channels;
static uint8_t source[513], polled[513], notified[513];
static atomic_uint completion;

static void copied(sf_dma_event_t event, void *user)
{
    (void)user;
    atomic_store(&completion, event == SF_DMA_DONE ? __get_IPSR() : UINT32_MAX);
}

static sf_err_t copy_both(sf_dma_channel_t first, sf_dma_channel_t second)
{
    sf_err_t status = sf_dma_start_copy(first, polled, source, sizeof(source));
    if (status != SF_OK) {
        return status;
    }
    status = sf_dma_copy_async(second, notified, source, sizeof(source), copied, NULL);
    if (status != SF_OK) {
        sf_dma_cancel(first);
        return status;
    }
    status = sf_dma_wait(first);
    for (unsigned ms = 0; ms < 100 && !atomic_load(&completion); ++ms) {
        sf_sleep_ms(1);
    }
    sf_dma_cancel(second);
    if (status != SF_OK) {
        return status;
    }
    if (!atomic_load(&completion)) {
        return SF_ERR_TIMEOUT;
    }
    if (atomic_load(&completion) != 16 + DMAC1_CH5_IRQn || memcmp(source, polled, sizeof(source)) ||
        memcmp(source, notified, sizeof(source))) {
        return SF_ERR_IO;
    }
    return SF_OK;
}

int sf_app_main(void)
{
    for (unsigned i = 0; i < sizeof(source); ++i) {
        source[i] = (uint8_t)(i * 37 + 11);
    }
    sf_err_t status = sf_dma_init(app_dma_channels);
    if (status != SF_OK) {
        return status;
    }
    sf_dma_channel_t first, second;
    status = sf_dma_acquire(SF_DMA_MEMORY, &first);
    if (status != SF_OK) {
        return status;
    }
    status = sf_dma_acquire(SF_DMA_MEMORY, &second);
    if (status == SF_OK) {
        status = copy_both(first, second);
        sf_dma_release(second);
    }
    sf_dma_release(first);
    return status;
}
