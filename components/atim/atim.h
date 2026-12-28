#ifndef SF_ATIM_H
#define SF_ATIM_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_atim_controller sf_atim_controller_t;
extern const sf_atim_controller_t sf_atim1;
#if defined(SF32LB57X)
extern const sf_atim_controller_t sf_atim2;
#endif

typedef struct sf_atim *sf_atim_handle_t;
typedef void (*sf_atim_callback_t)(sf_atim_handle_t timer, void *user);

typedef struct {
    uint32_t tick_hz;             /* Exact divisor of PCLK1. */
    uint32_t period_ticks;        /* 2..UINT32_MAX for the up-counter. */
    uint16_t repetition;          /* Additional periods per update. Zero updates every period. */
    bool one_shot;                /* Stop counting at the first update. */
    sf_atim_callback_t on_update; /* Optional IRQ callback at priority 5. */
    void *user;
} sf_atim_config_t;

/* Open stopped. The tick keeps its rate when HCLK changes. Serialize open and close,
 * and use all APIs from task context. Start reloads the entire interval.
 * Stop cancels any pending update callback and disconnects PWM outputs. */
sf_err_t sf_atim_open(const sf_atim_controller_t *controller, const sf_atim_config_t *config,
                      sf_atim_handle_t *out);
sf_err_t sf_atim_start(sf_atim_handle_t timer);
sf_err_t sf_atim_stop(sf_atim_handle_t timer);
sf_err_t sf_atim_count(sf_atim_handle_t timer, uint32_t *ticks);
sf_err_t sf_atim_close(sf_atim_handle_t timer);

/* Active-high PWM on primary outputs 1..4 of a periodic counter.
 * Configure while stopped. Live duty changes latch at the next update.
 * Disabling one channel disconnects it immediately. The application owns
 * routing and the electrical idle state of each pad. */
sf_err_t sf_atim_pwm_set(sf_atim_handle_t timer, unsigned channel, uint32_t high_ticks);
sf_err_t sf_atim_pwm_disable(sf_atim_handle_t timer, unsigned channel);

#ifdef __cplusplus
}
#endif
#endif
