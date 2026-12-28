#ifndef SF_ENCODER_H
#define SF_ENCODER_H

#include "components/timer/timer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_encoder *sf_encoder_handle_t;

typedef struct {
    uint8_t filter; /* Hardware filter code 0..15 on both phases. Zero bypasses filtering. */
    bool reverse;   /* Invert phase A to reverse the count direction. */
} sf_encoder_config_t;

/* Route A to CH1 and B to CH2 before opening. Opening takes the entire GPTIM
 * and starts a 16-bit quadrature counter from zero, four counts per cycle.
 * Task context only. Serialize opens and closes with other timer clients. */
sf_err_t sf_encoder_open(const sf_timer_controller_t *controller, const sf_encoder_config_t *config,
                         sf_encoder_handle_t *out);
/* Snapshot the position modulo 65536. Only success changes *ticks. */
sf_err_t sf_encoder_read(sf_encoder_handle_t encoder, uint16_t *ticks);
sf_err_t sf_encoder_close(sf_encoder_handle_t encoder);

#ifdef __cplusplus
}
#endif
#endif
