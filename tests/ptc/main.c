#include "components/btim/btim.h"
#include "components/ptc/ptc.h"
#include "components/runtime/api.h"
#include <stddef.h>

#define CHECK(test)                                                                                \
    do {                                                                                           \
        if (!(test))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

/* Test model stimulus in SRAM. The firmware only accesses the peripherals
 * through their regular SDK handles. */
volatile unsigned ptc_scenario;
volatile unsigned ptc_trigger;

int sf_app_main(void)
{
    sf_ptc_handle_t counter = NULL;
    sf_ptc_config_t cfg = {.event = SF_PTC_BTIM1_UPDATE};
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_ERR_INVALID_ARG);
    cfg.channel = 5;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_ERR_INVALID_ARG);
    cfg.channel = 1;
    cfg.event = (sf_ptc_event_t)0;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_ERR_INVALID_ARG);
    cfg.event = (sf_ptc_event_t)120;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_ERR_INVALID_ARG);
    cfg.event = SF_PTC_BTIM1_UPDATE;
    CHECK(sf_ptc_open(NULL, &cfg, &counter) == SF_ERR_INVALID_ARG);
    CHECK(sf_ptc_close(NULL) == SF_ERR_INVALID_ARG);
    const sf_btim_config_t periodic = {.tick_hz = 1000000, .period_ticks = 1000};
    sf_btim_handle_t timer;
    CHECK(sf_btim_open(&sf_btim1, &periodic, &timer) == SF_OK);
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_OK);
    sf_ptc_handle_t second = NULL;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &second) == SF_ERR_BUSY && !second);
    uint32_t ticks;
    CHECK(sf_ptc_count(counter, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 0);
    cfg.channel = 4;
    cfg.event = SF_PTC_GPTIM2_CH1;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &second) == SF_OK);
    CHECK(sf_btim_start(timer) == SF_OK);
    CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 3);
    CHECK(sf_ptc_count(second, &ticks) == SF_OK && ticks == 0);
    ptc_trigger = 10;
    CHECK(sf_ptc_count(second, &ticks) == SF_OK && ticks == 1);
    CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 3);
    CHECK(sf_btim_close(timer) == SF_OK);
    CHECK(sf_ptc_close(counter) == SF_OK);
    CHECK(sf_ptc_count(counter, &ticks) == SF_ERR_INVALID_STATE);
    CHECK(sf_ptc_close(counter) == SF_ERR_INVALID_STATE);
    ptc_trigger = 10;
    CHECK(sf_ptc_count(second, &ticks) == SF_OK && ticks == 2);
    CHECK(sf_ptc_close(second) == SF_OK);

    const uint8_t selectors[] = {2, 4, 5, 6, 7, 8, 10, 14, 15, 16, 18, 19, 20, 21};
    for (unsigned i = 0; i < sizeof(selectors); ++i) {
        cfg.channel = i % 4 + 1;
        cfg.event = (sf_ptc_event_t)(i + 1);
        CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_OK);
        ptc_trigger = selectors[i];
        CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 1);
        CHECK(sf_ptc_close(counter) == SF_OK);
    }

    cfg.channel = 1;
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_OK);
    ptc_scenario = 1;
    ptc_trigger = 21;
    CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 0);
    ptc_scenario = 2;
    ticks = 0xabc;
    CHECK(sf_ptc_count(counter, &ticks) == SF_ERR_IO && ticks == 0xabc);
    CHECK(sf_ptc_close(counter) == SF_OK);
    /* The first open resets PTC1 and clears the error. */
    CHECK(sf_ptc_open(&sf_ptc1, &cfg, &counter) == SF_OK);
    CHECK(sf_ptc_count(counter, &ticks) == SF_OK && ticks == 0);
    CHECK(sf_ptc_close(counter) == SF_OK);
    return 0;
}
