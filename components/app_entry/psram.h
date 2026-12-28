#ifndef SF_APP_ENTRY_PSRAM_H
#define SF_APP_ENTRY_PSRAM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Images using the standard entry with PSRAM link one implementation.
 * Prepare power, controllers and board wiring before caches or the heap
 * are active. Return false to stop startup before any bank probe. */
bool sf_app_prepare_psram(void);

#ifdef __cplusplus
}
#endif
#endif
