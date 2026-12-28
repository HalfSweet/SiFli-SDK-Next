#ifndef SF_I2S_H
#define SF_I2S_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_i2s_controller sf_i2s_controller_t;
extern const sf_i2s_controller_t sf_i2s1; /* RX on SF32LB57, RX and TX on SF32LB52. */
extern const sf_i2s_controller_t sf_i2s2; /* SF32LB57 only, RX and TX. */

typedef struct sf_i2s *sf_i2s_handle_t;

typedef enum {
    SF_I2S_CLOCK_XTAL,      /* 48 MHz crystal, 25 BCLKs per slot by default. */
    SF_I2S_CLOCK_AUDIO_PLL, /* Borrow a running 49.152 or 45.1584 MHz PLL, 32 by default. */
} sf_i2s_clock_t;

typedef struct {
    uint32_t sample_rate_hz;
    sf_i2s_clock_t clock;
    uint8_t slot_bits; /* BCLKs per channel. 0 selects the source default. */
    bool slave;        /* Receive BCLK and LRCK from the peer. */
} sf_i2s_config_t;

typedef struct {
    int16_t left;
    int16_t right;
} sf_i2s_frame_t;

/* Standard I2S timing, signed 16-bit stereo. The application routes pads and
 * keeps the selected clock running. Use 45.1584 MHz for 11025/22050/44100 Hz
 * and 49.152 MHz for other rates when selecting the audio PLL. */
sf_err_t sf_i2s_open(const sf_i2s_controller_t *controller, const sf_i2s_config_t *config,
                     sf_i2s_handle_t *out);
/* Each call starts and stops a finite burst. count is the number of stereo
 * frames. Errors can leave a partial transfer. Discard the block on RX failure.
 * All operations are task-only. Quiesce callers before closing. */
sf_err_t sf_i2s_read(sf_i2s_handle_t stream, sf_i2s_frame_t *frames, size_t count);
sf_err_t sf_i2s_write(sf_i2s_handle_t stream, const sf_i2s_frame_t *frames, size_t count);
sf_err_t sf_i2s_close(sf_i2s_handle_t stream);

#ifdef __cplusplus
}
#endif
#endif
