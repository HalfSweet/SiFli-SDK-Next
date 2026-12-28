#include "port.h"
#include <string.h>

static size_t started;

bool sf_psram_validate(const sf_psram_config_t *configs, size_t count)
{
    if (!configs || !count) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const sf_psram_config_t *cfg = &configs[i];
        if (!cfg->name || !cfg->name[0] || !cfg->controller || !cfg->clock_hz || !cfg->start ||
            !cfg->base || !cfg->size || cfg->base % 32 || cfg->size % 32 ||
            cfg->size > UINTPTR_MAX - cfg->base) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            const sf_psram_config_t *other = &configs[j];
            if (cfg->controller == other->controller || !strcmp(cfg->name, other->name) ||
                (cfg->base < other->base + other->size && other->base < cfg->base + cfg->size)) {
                return false;
            }
        }
    }
    return true;
}

bool sf_psram_init(void)
{
    if (!started && !sf_psram_validate(sf_psram_configs, sf_psram_count)) {
        return false;
    }
    /* Keep completed probes across retries. Do not publish a partial set. */
    while (started < sf_psram_count) {
        const sf_psram_config_t *cfg = &sf_psram_configs[started];
        uint16_t id = 0;
        if (!cfg->start(cfg, &id)) {
            return false;
        }
        sf_psram_devices[started] = (sf_psram_info_t){
            .name = cfg->name,
            .base = cfg->base,
            .size = cfg->size,
            .clock_hz = cfg->clock_hz,
            .controller = cfg->controller,
            .id = id,
        };
        ++started;
    }
    return true;
}

bool sf_psram_ready(void)
{
    return started && started == sf_psram_count;
}

const sf_psram_info_t *sf_psram_info(const char *name)
{
    if (name && sf_psram_ready()) {
        for (size_t i = 0; i < sf_psram_count; ++i) {
            if (!strcmp(name, sf_psram_devices[i].name)) {
                return &sf_psram_devices[i];
            }
        }
    }
    return NULL;
}
