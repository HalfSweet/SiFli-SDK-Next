#include "components/log/log.h"
#include "components/memory/memory.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stdio.h>

int sf_app_main(void)
{
    SF_LOGI("hello", "Hello from SiFli SDK Next");

    /* The log formatter covers integers and strings. printf also takes floats. */
    sf_mem_stats_t heap;
    if (sf_mem_get_stats(&heap)) {
        printf("Heap: %.1f KiB free\n", (double)heap.free_bytes / 1024);
    }
    for (unsigned seconds = 0;; ++seconds) {
        SF_LOGI("hello", "Running for %u s", seconds);
        sf_sleep_ms(1000);
    }
}
