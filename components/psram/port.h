#ifndef SF_PSRAM_PORT_H
#define SF_PSRAM_PORT_H

#include "psram.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_psram_config sf_psram_config_t;

struct sf_psram_config {
    const char *name;
    uintptr_t base;
    size_t size;
    uint32_t clock_hz;
    unsigned controller;
    /* Called before heap and cache setup. Leave the controller disabled on
     * failure so a subsequent boot-time call can retry this bank. */
    bool (*start)(const sf_psram_config_t *cfg, uint16_t *id);
};

/* Generated together, with one descriptor slot per configuration. */
extern const sf_psram_config_t sf_psram_configs[];
extern sf_psram_info_t sf_psram_devices[];
extern const size_t sf_psram_count;

bool sf_psram_validate(const sf_psram_config_t *configs, size_t count);
bool sf57_psram_start(const sf_psram_config_t *cfg, uint16_t *id);
bool sf58_psram_start(const sf_psram_config_t *cfg, uint16_t *id);

#ifdef __cplusplus
}
#endif
#endif
