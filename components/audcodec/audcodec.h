#ifndef SF_AUDCODEC_H
#define SF_AUDCODEC_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The analog audio block of the chip: one speaker output, one microphone input
 * and the audio PLL. The audio processor moves the samples. */
typedef struct sf_audcodec_controller sf_audcodec_controller_t;
extern const sf_audcodec_controller_t sf_audcodec;

typedef struct sf_audcodec *sf_audcodec_handle_t;

typedef struct {
    /* 8000, 12000, 16000, 24000, 32000 or 48000 Hz from the 48 MHz crystal.
     * 11025, 22050 or 44100 Hz from the audio PLL at 44.1 MHz. Both directions
     * share it. */
    uint32_t sample_rate_hz;
    bool dac; /* The analog output. */
    bool adc; /* The microphone bias and the first converter. */
} sf_audcodec_config_t;

/* A rate of the 44.1 kHz family runs from the PLL. The audio processor takes
 * its sample clock from the same source. */
static inline bool sf_audcodec_uses_pll(uint32_t sample_rate_hz)
{
    return sample_rate_hz % 11025u == 0;
}

/* Task context. Powers the references, locks the PLL for its rates, then starts
 * the microphone and the output in this order. The output starts muted. Takes
 * about 20 ms for the output, 30 ms more with the microphone and 10 ms more for
 * each of up to eight attempts to lock the PLL. SF_ERR_NOT_SUPPORTED for another
 * rate, SF_ERR_TIMEOUT when the PLL does not lock. */
sf_err_t sf_audcodec_open(const sf_audcodec_controller_t *controller,
                          const sf_audcodec_config_t *config, sf_audcodec_handle_t *out);

/* Gains are hundredths of a decibel in steps of 50. The output takes -3600..0,
 * initially 0. The microphone takes -6000..3000 behind its analog amplifier,
 * whose gain is fixed, initially 0. SF_ERR_INVALID_STATE for a direction that
 * is off. */
sf_err_t sf_audcodec_set_dac_gain(sf_audcodec_handle_t codec, int16_t gain);
sf_err_t sf_audcodec_set_adc_gain(sf_audcodec_handle_t codec, int16_t gain);
/* Unmute after the audio processor plays and the amplifier of the board is on. */
sf_err_t sf_audcodec_mute_dac(sf_audcodec_handle_t codec, bool mute);

/* Powers everything down. Stop the audio processor and the amplifier first. */
sf_err_t sf_audcodec_close(sf_audcodec_handle_t codec);

#ifdef __cplusplus
}
#endif
#endif
