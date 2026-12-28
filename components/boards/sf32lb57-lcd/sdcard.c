#include "components/boards/sf32lb57-lcd/sdcard.h"
#include "components/pinmux/pinmux.h"

static const sf_pad_t pads[] = {SF_PA10, SF_PA09, SF_PA08};
static sf_pin_state_t saved[3];
static unsigned routed;
static sf_sdcard_handle_t active;
static bool stopped;

static sf_err_t restore(void)
{
    while (routed) {
        unsigned i = routed - 1;
        sf_err_t err = sf_pin_restore(pads[i], &saved[i]);
        if (err != SF_OK) {
            return err;
        }
        --routed;
    }
    return SF_OK;
}

sf_err_t sf32lb57_lcd_sdcard_open(sf_sdcard_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    if (active) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = restore();
    if (err != SF_OK) {
        return err;
    }
    /* Connect the clock last, after both bidirectional signals. */
    const sf_pin_config_t configs[] = {
        {.signal = SF_SD1_DIO0, .input = SF_INPUT_ENABLE, .pull = SF_PULL_UP},
        {.signal = SF_SD1_CMD, .input = SF_INPUT_ENABLE, .pull = SF_PULL_UP},
        {.signal = SF_SD1_CLK, .input = SF_INPUT_DISABLE, .pull = SF_PULL_NONE},
    };
    for (unsigned i = 0; i < sizeof(pads) / sizeof(pads[0]); ++i) {
        err = sf_pin_save(pads[i], &saved[i]);
        if (err != SF_OK) {
            break;
        }
        ++routed;
        err = sf_pin_configure(pads[i], &configs[i]);
        if (err != SF_OK) {
            break;
        }
    }
    if (err == SF_OK) {
        sf_sdcard_config_t config = {.clock_hz = 12000000, .bus_width = 1};
        err = sf_sdcard_open(&sf_sdmmc1, &config, &active);
    }
    if (err != SF_OK) {
        sf_err_t cleanup = restore();
        return cleanup == SF_OK ? err : cleanup;
    }
    stopped = false;
    *out = active;
    return SF_OK;
}

sf_err_t sf32lb57_lcd_sdcard_close(sf_sdcard_handle_t card)
{
    if (!card || card != active) {
        return SF_ERR_INVALID_STATE;
    }
    if (!stopped) {
        sf_err_t err = sf_sdcard_close(card);
        if (err != SF_OK) {
            return err;
        }
        stopped = true;
    }
    sf_err_t err = restore();
    if (err == SF_OK) {
        active = NULL;
    }
    return err;
}
