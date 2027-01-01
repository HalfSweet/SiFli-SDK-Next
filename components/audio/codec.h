#ifndef SF_AUDIO_CODEC_H
#define SF_AUDIO_CODEC_H

#include "components/audio/audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The speaker output and the microphone input of the chip as endpoints. Both
 * are mono and run at the one rate that open selects. */
typedef struct sf_audio_codec *sf_audio_codec_handle_t;

typedef struct {
    /* 8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100 or 48000 Hz. */
    uint32_t rate_hz;
    /* A ring of two periods for each direction in use, in memory that DMA can
     * reach and aligned to four bytes. samples is a multiple of 4 up to 32764.
     * A period of 10 ms at 16 kHz takes a ring of 320 samples. NULL leaves the
     * direction off. */
    int16_t *playback;
    size_t playback_samples;
    int16_t *capture;
    size_t capture_samples;
} sf_audio_codec_config_t;

/* Task context. Powers the analog parts with the output muted, which takes
 * about 50 ms. SF_ERR_TIMEOUT when the PLL of the 44.1 kHz rates does not lock.
 * The image reserves one DMA channel for each direction. */
sf_err_t sf_audio_codec_open(const sf_audio_codec_config_t *config, sf_audio_codec_handle_t *out);

/* Views for sf_audio_output_open and sf_audio_input_open, valid until close.
 * NULL for a direction that is off. The sink unmutes when its output opens.
 * Its gain covers -3600..0 and mutes below, in steps of 50. Turn the amplifier
 * of the board on after the output is open and off before it closes. */
const sf_audio_sink_t *sf_audio_codec_sink(sf_audio_codec_handle_t codec);
const sf_audio_source_t *sf_audio_codec_source(sf_audio_codec_handle_t codec);

/* -6000..3000, digital, behind the fixed gain of the microphone amplifier. */
sf_err_t sf_audio_codec_set_mic_gain(sf_audio_codec_handle_t codec, int16_t gain);

/* How often a stream started over because its period interrupt came more than
 * one period late. Each time costs up to two periods of sound. */
uint32_t sf_audio_codec_restarts(sf_audio_codec_handle_t codec);

/* Close the output and the input first, otherwise SF_ERR_BUSY. */
sf_err_t sf_audio_codec_close(sf_audio_codec_handle_t codec);

#ifdef __cplusplus
}
#endif
#endif
