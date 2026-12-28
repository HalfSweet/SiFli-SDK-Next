#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t host_id, controller_id, challenge, response, vtor;
} sf57_controller_boot_t;

/* Returns NULL on success or the failed stage. The caller owns the controller
 * until reset. Requires uncached IPC windows. sf_clock_set_hclk returns SF_ERR_BUSY
 * from this call on. */
const char *sf57_controller_start(const uint8_t *image, size_t size,
                                  sf57_controller_boot_t *report);

#ifdef __cplusplus
}
#endif
