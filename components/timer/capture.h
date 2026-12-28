#ifndef SF_CAPTURE_H
#define SF_CAPTURE_H
#include "components/timer/timer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SF_CAPTURE_RISING,
    SF_CAPTURE_FALLING,
    SF_CAPTURE_BOTH,
} sf_capture_edge_t;

typedef struct {
    sf_capture_edge_t edge;
    uint8_t divider; /* Latch every 1, 2, 4 or 8 matching edges. Zero selects 1. */
    uint8_t filter;  /* Hardware ICxF code 0..15. Zero bypasses the filter. */
} sf_capture_config_t;

typedef struct {
    uint16_t ticks;   /* Counter value at capture, modulo period_ticks. */
    bool overcapture; /* Hardware detected an overwritten sample. */
} sf_capture_sample_t;

/* Configure direct inputs 1..4 on a stopped periodic timer. Disable all PWM
 * channels first. A stop discards unread events but keeps the configuration. */
sf_err_t sf_capture_set(sf_timer_handle_t timer, unsigned channel,
                        const sf_capture_config_t *config);
sf_err_t sf_capture_disable(sf_timer_handle_t timer, unsigned channel);

/* Consume one latched timestamp while running. SF_ERR_BUSY means no edge or
 * timer lock contention. An error leaves *sample unchanged. */
sf_err_t sf_capture_read(sf_timer_handle_t timer, unsigned channel, sf_capture_sample_t *sample);

#ifdef __cplusplus
}
#endif
#endif
