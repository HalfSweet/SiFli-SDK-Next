#include "components/btim/btim.h"
#include "components/lptim/lptim.h"
#include "components/power/power.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"

/* Inspect these in a debugger after exit. SWD is unavailable during sleep. */
volatile uint32_t lpclk_hz, sleep_sources, sleep_ms;

/* The low-frequency source is uncalibrated. Compare it with HXT48 first. */
static sf_err_t measure(sf_btim_handle_t reference, uint32_t *hz)
{
    const sf_lptim_config_t config = {.clock = SF_LPTIM_LPCLK, .divider = 1, .reload = 0xffffff};
    sf_lptim_handle_t slow;
    sf_err_t err = sf_lptim_open(&sf_lptim1, &config, &slow);
    if (err != SF_OK) {
        return err;
    }
    uint32_t first, last, ticks;
    err = sf_lptim_start(slow);
    if (err == SF_OK) {
        err = sf_btim_count(reference, &first);
    }
    if (err == SF_OK) {
        sf_sleep_ms(100);
        err = sf_lptim_count(slow, &ticks);
    }
    if (err == SF_OK) {
        err = sf_btim_count(reference, &last);
    }
    if (err == SF_OK) {
        *hz = (uint32_t)((uint64_t)ticks * 1000000 / (last - first));
    }
    sf_err_t closed = sf_lptim_close(slow);
    return err == SF_OK ? closed : err;
}

int sf_app_main(void)
{
    const sf_btim_config_t config = {.tick_hz = 1000000, .period_ticks = 1ULL << 32};
    sf_btim_handle_t reference;
    sf_err_t err = sf_btim_open(&sf_btim2, &config, &reference);
    if (err != SF_OK) {
        return err;
    }
    uint32_t hz = 0;
    err = sf_btim_start(reference);
    if (err == SF_OK) {
        err = measure(reference, &hz);
    }
    /* An open timer holds the clocks. Close it before sleeping. */
    sf_err_t closed = sf_btim_close(reference);
    if (err == SF_OK) {
        err = closed;
    }
    if (err != SF_OK) {
        return err;
    }
    lpclk_hz = hz;
    const sf_power_sleep_config_t sleep = {.lpclk_hz = hz, .timeout_ms = 500};
    sf_power_wake_t wake;
    err = sf_power_light_sleep(&sleep, &wake);
    if (err == SF_OK) {
        sleep_sources = wake.sources;
        sleep_ms = wake.elapsed_ms;
    }
    return err;
}
