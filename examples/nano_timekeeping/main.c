#include "components/btim/btim.h"
#include "components/lptim/lptim.h"
#include "components/rtc/rtc.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stddef.h>

/* Inspect these in a debugger. A cold RTC is left uninitialized. */
volatile uint32_t elapsed_us, low_power_ticks;
volatile sf_err_t calendar_status;
volatile sf_rtc_datetime_t calendar_sample;

static sf_err_t measure(sf_btim_handle_t reference)
{
    const sf_lptim_config_t config = {
        .clock = SF_LPTIM_LPCLK,
        .divider = 1,
        .reload = 0xffffff,
    };
    sf_lptim_handle_t slow;
    sf_err_t err = sf_lptim_open(&sf_lptim1, &config, &slow);
    if (err != SF_OK) {
        return err;
    }
    err = sf_lptim_start(slow);
    uint32_t start, end, ticks;
    if (err == SF_OK) {
        err = sf_btim_count(reference, &start);
    }
    if (err == SF_OK) {
        sf_sleep_ms(100);
        err = sf_lptim_count(slow, &ticks);
    }
    if (err == SF_OK) {
        err = sf_btim_count(reference, &end);
    }
    if (err == SF_OK) {
        elapsed_us = end - start;
        low_power_ticks = ticks;
    }
    sf_err_t closed = sf_lptim_close(slow);
    return err == SF_OK ? closed : err;
}

int sf_app_main(void)
{
    sf_rtc_handle_t rtc;
    sf_err_t err = sf_rtc_open(&sf_rtc, NULL, &rtc);
    if (err != SF_OK) {
        return err;
    }
    sf_rtc_datetime_t now;
    calendar_status = sf_rtc_read(rtc, &now);
    if (calendar_status == SF_OK) {
        calendar_sample = now;
    }
    err = sf_rtc_close(rtc);
    if (err != SF_OK) {
        return err;
    }
    const sf_btim_config_t config = {.tick_hz = 1000000, .period_ticks = 1ULL << 32};
    sf_btim_handle_t reference;
    err = sf_btim_open(&sf_btim2, &config, &reference);
    if (err != SF_OK) {
        return err;
    }
    err = sf_btim_start(reference);
    if (err == SF_OK) {
        err = measure(reference);
    }
    sf_err_t closed = sf_btim_close(reference);
    return err == SF_OK ? closed : err;
}
