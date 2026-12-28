#ifndef SF_PDM_H
#define SF_PDM_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_pdm_controller sf_pdm_controller_t;
extern const sf_pdm_controller_t sf_pdm1;
extern const sf_pdm_controller_t sf_pdm2; /* SF32LB57 only. */

typedef struct sf_pdm *sf_pdm_handle_t;

typedef enum {
    SF_PDM_LEFT,
    SF_PDM_RIGHT,
    SF_PDM_STEREO,
} sf_pdm_channels_t;

typedef struct {
    uint32_t sample_rate_hz; /* 8000, 16000, 32000 or 48000, per channel. */
    sf_pdm_channels_t channels;
} sf_pdm_config_t;

/* Task context. Serialize open/close and keep the crystal clock stable.
 * Route CLK and DATA and supply microphone power in board/application code. */
sf_err_t sf_pdm_open(const sf_pdm_controller_t *controller, const sf_pdm_config_t *config,
                     sf_pdm_handle_t *out);
/* Set raw PGA codes (0..127, initial 0x26) for subsequent captures. */
sf_err_t sf_pdm_set_gain(sf_pdm_handle_t mic, unsigned left, unsigned right);
/* A finite capture of signed 16-bit PCM. count is an even number of samples.
 * In stereo each pair is one left/right frame. Discard the block on error. */
sf_err_t sf_pdm_read(sf_pdm_handle_t mic, int16_t *samples, size_t count);
sf_err_t sf_pdm_close(sf_pdm_handle_t mic);

#ifdef __cplusplus
}
#endif
#endif
