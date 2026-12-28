#include "components/pinmux/pinmux.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "components/timer/pwm.h"

/* Observe PA41 on the Nano expansion header with a scope. */
int sf_app_main(void)
{
    const sf_timer_config_t timing = {.tick_hz = 1000000, .period_ticks = 1000};
    sf_timer_handle_t timer;
    sf_err_t err = sf_timer_open(&sf_gptim1, &timing, &timer);
    if (err != SF_OK) {
        return err;
    }

    sf_pin_state_t saved;
    err = sf_pin_save(SF_PA41, &saved);
    if (err == SF_OK) {
        const sf_pin_config_t output = {
            .signal = SF_GPTIM1_CH1, .pull = SF_PULL_NONE, .input = SF_INPUT_DISABLE};
        err = sf_pwm_set(timer, 1, 250);
        if (err == SF_OK) {
            err = sf_timer_start(timer);
        }
        if (err == SF_OK) {
            err = sf_pin_configure(SF_PA41, &output);
        }
        if (err == SF_OK) {
            sf_sleep_ms(500);
            err = sf_pwm_set(timer, 1, 750);
            if (err == SF_OK) {
                sf_sleep_ms(500);
            }
        }
        sf_err_t restored = sf_pin_restore(SF_PA41, &saved);
        if (err == SF_OK) {
            err = restored;
        }
    }
    sf_err_t closed = sf_timer_close(timer);
    return err == SF_OK ? closed : err;
}
