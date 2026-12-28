#include "components/boards/sf32lb57-lcd/pdm.h"
#include "components/boards/sf32lb57-lcd/expander.h"
#include "components/pinmux/pinmux.h"
#include "components/runtime/time.h"

enum { PDM_PWREN = 1u << 4, POWER_SETTLE_MS = 5 };
static sf32lb57_lcd_expander_t power;
static sf_pin_state_t pads[2];
static unsigned saved;
static sf_pdm_handle_t active;
static bool stopped;

sf_err_t sf32lb57_lcd_pdm_close(sf_pdm_handle_t mic)
{
    if (!mic || mic != active) {
        return SF_ERR_INVALID_STATE;
    }
    if (!stopped) {
        sf_err_t err = sf_pdm_close(mic);
        if (err != SF_OK) {
            return err;
        }
        stopped = true;
    }
    /* Disconnect the clock first and release power last. */
    while (saved) {
        const sf_pin_state_t *state = &pads[saved - 1];
        sf_err_t err = sf_pin_restore(state->pad, state);
        if (err != SF_OK) {
            return err;
        }
        --saved;
    }
    if (power.mask) {
        sf_err_t err = sf32lb57_lcd_expander_close(&power);
        if (err != SF_OK) {
            return err;
        }
    }
    active = NULL;
    return SF_OK;
}

static sf_err_t route(sf_pad_t pad, const sf_pin_config_t *config)
{
    sf_err_t err = sf_pin_save(pad, &pads[saved]);
    if (err == SF_OK) {
        ++saved;
        err = sf_pin_configure(pad, config);
    }
    return err;
}

sf_err_t sf32lb57_lcd_pdm_open(sf_i2c_bus_handle_t bus, const sf_pdm_config_t *config,
                               sf_pdm_handle_t *out)
{
    if (!bus || !config || !out) {
        return SF_ERR_INVALID_ARG;
    }
    if (active) {
        return SF_ERR_BUSY;
    }
    /* Claim PDM1 before touching shared board resources. The microphone
     * clock stays stopped until the application requests a capture. */
    sf_err_t err = sf_pdm_open(&sf_pdm1, config, &active);
    if (err != SF_OK) {
        return err;
    }
    stopped = false;
    err = sf32lb57_lcd_expander_open(&power, bus, SF_AW9523_PORT0, PDM_PWREN);
    if (err == SF_OK) {
        err = sf32lb57_lcd_expander_write(&power, PDM_PWREN, true);
    }
    if (err == SF_OK) {
        /* One extra millisecond covers a partial first RTOS tick. */
        sf_sleep_ms(POWER_SETTLE_MS + 1);
        bool high;
        err = sf32lb57_lcd_expander_read(&power, PDM_PWREN, &high);
        if (err == SF_OK && !high) {
            err = SF_ERR_IO;
        }
    }
    if (err == SF_OK) {
        const sf_pin_config_t data = {
            .signal = SF_PDM1_DATA, .pull = SF_PULL_DOWN, .input = SF_INPUT_ENABLE};
        err = route(SF_PA55, &data);
    }
    if (err == SF_OK) {
        const sf_pin_config_t clock = {
            .signal = SF_PDM1_CLK, .pull = SF_PULL_NONE, .input = SF_INPUT_DISABLE};
        err = route(SF_PA56, &clock);
    }
    if (err != SF_OK) {
        sf_err_t cleanup = sf32lb57_lcd_pdm_close(active);
        if (cleanup != SF_OK) {
            *out = active;
            return cleanup;
        }
        return err;
    }
    *out = active;
    return SF_OK;
}
