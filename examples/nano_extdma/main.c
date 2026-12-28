#include "components/extdma/extdma.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stdatomic.h>
#include <string.h>

static uint32_t source[256], destination[256];
static atomic_uint completion;

static void copied(sf_dma_event_t event, void *user)
{
    (void)user;
    atomic_store(&completion, event == SF_DMA_DONE ? 1 : 2);
}

int sf_app_main(void)
{
    sf_extdma_handle_t engine;
    sf_err_t err = sf_extdma_open(&engine);
    if (err != SF_OK) {
        return err;
    }
    err = sf_extdma_fill(engine, source, 0x5132a5f0, sizeof(source));
    if (err == SF_OK) {
        err = sf_extdma_copy_async(engine, destination, source, sizeof(source), copied, NULL);
    }
    if (err == SF_OK) {
        for (unsigned ms = 0; ms < 100 && !atomic_load(&completion); ++ms) {
            sf_sleep_ms(1);
        }
        if (!atomic_load(&completion)) {
            sf_extdma_cancel(engine);
            err = SF_ERR_TIMEOUT;
        } else if (atomic_load(&completion) != 1 || source[0] != 0x5132a5f0 ||
                   memcmp(source, destination, sizeof(source))) {
            err = SF_ERR_IO;
        }
    }
    sf_err_t close = sf_extdma_close(engine);
    return err == SF_OK ? close : err;
}
