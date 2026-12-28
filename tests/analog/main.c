#include "components/analog/internal.h"
#include "components/gpadc/gpadc.h"
#include "components/runtime/api.h"
#if defined(SF32LB52X)
#include "components/tsen/tsen.h"
#endif

#if defined(SF32LB57X)
enum { SLOTS = 12, BASE = 0xa234 };
#else
enum { SLOTS = 8, BASE = 0x234 };
#endif

static int scan_all(sf_gpadc_handle_t adc)
{
    sf_gpadc_channel_t channels[SLOTS];
    uint16_t codes[SLOTS];
    for (unsigned i = 0; i < SLOTS - 1; ++i) {
        channels[i] = (sf_gpadc_channel_t)i;
    }
    channels[SLOTS - 1] = SF_GPADC_VBAT;
    if (sf_gpadc_scan(adc, channels, SLOTS, codes) != SF_OK) {
        return __LINE__;
    }
    for (unsigned i = 0; i < SLOTS; ++i) {
        if (codes[i] != BASE + i) {
            return __LINE__;
        }
    }
    return 0;
}

int sf_app_main(void)
{
    sf_gpadc_handle_t adc, other = NULL;
    sf_gpadc_config_t cfg = {.supply = SF_GPADC_AVDD_DEFAULT};
    uint16_t code = 0xffff;
    if (sf_gpadc_open(NULL, &cfg, &other) != SF_ERR_INVALID_ARG ||
        sf_gpadc_open(&sf_gpadc1, NULL, &other) != SF_ERR_INVALID_ARG ||
        sf_gpadc_open(&sf_gpadc1, &cfg, NULL) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
#if defined(SF32LB52X)
    sf_tsen_sample_t t;
    if (sf_tsen_read(NULL) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
#endif
    if (sf_gpadc_open(&sf_gpadc1, &cfg, &adc) != SF_OK ||
        sf_gpadc_open(&sf_gpadc1, &cfg, &other) != SF_ERR_BUSY || other) {
        return __LINE__;
    }
    const sf_gpadc_channel_t repeated[] = {SF_GPADC_IN2, SF_GPADC_IN6, SF_GPADC_IN2};
    if (sf_gpadc_read(adc, (sf_gpadc_channel_t)-1, &code) != SF_ERR_INVALID_ARG ||
        sf_gpadc_read(adc, SF_GPADC_IN1, NULL) != SF_ERR_INVALID_ARG ||
        sf_gpadc_scan(adc, NULL, 1, &code) != SF_ERR_INVALID_ARG ||
        sf_gpadc_scan(adc, repeated, 0, &code) != SF_ERR_INVALID_ARG ||
        sf_gpadc_scan(adc, repeated, SLOTS + 1, &code) != SF_ERR_INVALID_ARG || code != 0xffff) {
        return __LINE__;
    }
#if defined(SF32LB52X)
    if (sf_gpadc_read(adc, SF_GPADC_IN7, &code) != SF_ERR_INVALID_ARG) {
        return __LINE__;
    }
#endif
    sf_analog_guard_t guard;
    if (sf_analog_acquire(&guard, SF_GATE_GPADC) != SF_OK ||
        sf_gpadc_read(adc, SF_GPADC_VBAT, &code) != SF_ERR_BUSY) {
        return __LINE__;
    }
#if defined(SF32LB52X)
    if (sf_tsen_read(&t) != SF_ERR_BUSY) {
        return __LINE__;
    }
#endif
    sf_analog_release(&guard);
    int result = scan_all(adc);
    if (result) {
        return result;
    }
    /* Inject a stalled converter. */
    if (sf_gpadc_read(adc, SF_GPADC_IN0, &code) != SF_ERR_TIMEOUT || code != 0xffff) {
        return __LINE__;
    }
#if defined(SF32LB52X)
    /* The second temperature event is missing. */
    if (sf_tsen_read(&t) != SF_OK || t.raw != 1073 || t.millicelsius != 25047 ||
        sf_tsen_read(&t) != SF_ERR_TIMEOUT || t.raw != 1073 || t.millicelsius != 25047 ||
        sf_tsen_read(&t) != SF_OK || t.raw != 650 || t.millicelsius != -6322) {
        return __LINE__;
    }
#endif
    uint16_t observed[3];
    if (sf_gpadc_scan(adc, repeated, 3, observed) != SF_OK || observed[0] != BASE + 2 ||
        observed[1] != BASE + 6 || observed[2] != BASE + 2) {
        return __LINE__;
    }
    if (sf_gpadc_close(adc) != SF_OK ||
        sf_gpadc_read(adc, SF_GPADC_IN0, &code) != SF_ERR_INVALID_STATE ||
        sf_gpadc_close(adc) != SF_ERR_INVALID_STATE) {
        return __LINE__;
    }
    cfg.supply = SF_GPADC_AVDD_1V8;
    if (sf_gpadc_open(&sf_gpadc1, &cfg, &adc) != SF_OK ||
        sf_gpadc_read(adc, SF_GPADC_VBAT, &code) != SF_OK || code != BASE + SLOTS - 1 ||
        sf_gpadc_close(adc) != SF_OK) {
        return __LINE__;
    }
    return 0;
}
