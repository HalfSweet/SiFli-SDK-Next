#ifndef SF_PSRAM_H
#define SF_PSRAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    uintptr_t base;
    size_t size;
    uint32_t clock_hz;
    unsigned controller; /* One-based controller number. */
    uint16_t id;         /* HyperBus ID0, or Xccela MR1 with MR2 in the high byte. */
} sf_psram_info_t;

/* Single-threaded cold start after controller preparation and board routing.
 * Bank probes overwrite memory. Repeated calls skip all successfully started
 * banks, including after a partial failure. */
bool sf_psram_init(void);
bool sf_psram_ready(void);

/* Look up a configured instance by name. Returns NULL for unknown names or
 * until all banks are ready. Descriptors remain valid until reset. */
const sf_psram_info_t *sf_psram_info(const char *name);

#ifdef __cplusplus
}
#endif
#endif
