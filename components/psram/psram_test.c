#include "port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

static _Alignas(32) uint8_t display[8192];
static _Alignas(32) uint8_t scratch[4096];
static unsigned display_starts, scratch_starts;

static bool start_display(const sf_psram_config_t *cfg, uint16_t *id)
{
    ++display_starts;
    CHECK(cfg->controller == 3 && cfg->clock_hz == 80000000);
    CHECK(cfg->base == (uintptr_t)display && cfg->size == sizeof(display));
    memset((void *)cfg->base, 0xa5, cfg->size);
    *id = 0x1234;
    return true;
}

static bool start_scratch(const sf_psram_config_t *cfg, uint16_t *id)
{
    ++scratch_starts;
    CHECK(cfg->controller == 1 && cfg->clock_hz == 32000000);
    CHECK(cfg->base == (uintptr_t)scratch && cfg->size == sizeof(scratch));
    CHECK(!sf_psram_ready() && !sf_psram_info("display"));
    if (scratch_starts == 1) {
        return false;
    }
    memset((void *)cfg->base, 0x5a, cfg->size);
    *id = 0xabcd;
    return true;
}

/* Stand in for the generated bindings. The controller numbers are sparse
 * and deliberately out of order. */
const sf_psram_config_t sf_psram_configs[] = {
    {"display", (uintptr_t)display, sizeof(display), 80000000, 3, start_display},
    {"scratch", (uintptr_t)scratch, sizeof(scratch), 32000000, 1, start_scratch},
};
const size_t sf_psram_count = sizeof(sf_psram_configs) / sizeof(sf_psram_configs[0]);
sf_psram_info_t sf_psram_devices[2];

static void check_validation(void)
{
    sf_psram_config_t banks[] = {sf_psram_configs[0], sf_psram_configs[1]};
    CHECK(!sf_psram_validate(NULL, 2));
    CHECK(!sf_psram_validate(banks, 0));
    CHECK(sf_psram_validate(banks, 1));
    CHECK(sf_psram_validate(banks, 2));

    char duplicate[] = "display";
    banks[1].name = duplicate;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1].name = NULL;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1].name = "";
    CHECK(!sf_psram_validate(banks, 2));
    banks[1] = sf_psram_configs[1];
    banks[1].controller = banks[0].controller;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1].controller = 0;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1] = sf_psram_configs[1];
    banks[1].clock_hz = 0;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1] = sf_psram_configs[1];
    banks[1].start = NULL;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1] = sf_psram_configs[1];
    banks[1].size = 0;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1].size = 63;
    CHECK(!sf_psram_validate(banks, 2));
    banks[1] = sf_psram_configs[1];
    banks[0].base = 0x4000;
    const uintptr_t bad_bases[] = {0, 1, 0x3020, 0x4000, 0x4800, 0x5fe0, UINTPTR_MAX - 31};
    for (size_t i = 0; i < sizeof(bad_bases) / sizeof(bad_bases[0]); ++i) {
        banks[1].base = bad_bases[i];
        CHECK(!sf_psram_validate(banks, 2));
    }
    banks[1].base = 0x3000;
    CHECK(sf_psram_validate(banks, 2));
    banks[1].base = 0x6000;
    CHECK(sf_psram_validate(banks, 2));
    CHECK(!display_starts && !scratch_starts);
}

int main(void)
{
    check_validation();
    CHECK(!sf_psram_ready() && !sf_psram_info("display"));
    CHECK(!sf_psram_init());
    CHECK(display_starts == 1 && scratch_starts == 1);
    CHECK(!sf_psram_ready() && !sf_psram_info("display") && !sf_psram_info("scratch"));
    CHECK(display[sizeof(display) - 1] == 0xa5 && !scratch[0]);
    display[0] = 42;

    CHECK(sf_psram_init() && sf_psram_ready());
    CHECK(display_starts == 1 && scratch_starts == 2);
    CHECK(display[0] == 42 && scratch[sizeof(scratch) - 1] == 0x5a);
    CHECK(!sf_psram_info(NULL) && !sf_psram_info("") && !sf_psram_info("unknown"));
    char name[] = "display";
    const sf_psram_info_t *a = sf_psram_info(name);
    const sf_psram_info_t *b = sf_psram_info("scratch");
    CHECK(a && b && a != b && a->id == 0x1234 && b->id == 0xabcd);
    CHECK(a->controller == 3 && a->clock_hz == 80000000 && !strcmp(a->name, "display"));
    CHECK(b->controller == 1 && b->clock_hz == 32000000 && !strcmp(b->name, "scratch"));
    CHECK(a->base == (uintptr_t)display && a->size == sizeof(display));
    CHECK(b->base == (uintptr_t)scratch && b->size == sizeof(scratch));

    scratch[0] = 99;
    CHECK(sf_psram_init() && sf_psram_ready());
    CHECK(sf_psram_info(name) == a && sf_psram_info("scratch") == b);
    CHECK(display_starts == 1 && scratch_starts == 2);
    CHECK(display[0] == 42 && scratch[0] == 99);
    return 0;
}
