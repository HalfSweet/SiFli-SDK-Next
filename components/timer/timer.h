#ifndef SF_TIMER_H
#define SF_TIMER_H
#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_timer_controller sf_timer_controller_t;
extern const sf_timer_controller_t sf_gptim1;
extern const sf_timer_controller_t sf_gptim2;

typedef struct sf_timer *sf_timer_handle_t;
typedef void (*sf_timer_callback_t)(sf_timer_handle_t timer, void *user);

typedef struct {
    uint32_t tick_hz;      /* Must divide the input clock exactly. */
    uint32_t period_ticks; /* 1..65536. */
    bool one_shot;
    sf_timer_callback_t on_update; /* Optional ISR callback, priority 5. */
    void *user;
} sf_timer_config_t;

/* Open stopped. The tick keeps its rate when HCLK changes. Serialize lifetime
 * changes. Task APIs try the timer lock once. Start reloads the entire period. */
sf_err_t sf_timer_open(const sf_timer_controller_t *controller, const sf_timer_config_t *config,
                       sf_timer_handle_t *out);
sf_err_t sf_timer_start(sf_timer_handle_t timer);
sf_err_t sf_timer_stop(sf_timer_handle_t timer);
sf_err_t sf_timer_count(sf_timer_handle_t timer, uint16_t *ticks);
sf_err_t sf_timer_close(sf_timer_handle_t timer);

#ifdef __cplusplus
}
#endif
#endif
