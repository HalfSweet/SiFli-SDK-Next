#ifndef SF_AUDPRC_H
#define SF_AUDPRC_H

#include "components/audprc/equalizer.h"
#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The audio processor moves samples between memory and the codec of the chip.
 * This driver runs its playback channel 0 and its capture channel 0 with
 * mono 16-bit samples, each from a ring that DMA walks without end. */
typedef struct sf_audprc_controller sf_audprc_controller_t;
extern const sf_audprc_controller_t sf_audprc;

typedef struct sf_audprc *sf_audprc_handle_t;

/* Interrupt context at NVIC priority 5, once per half of a ring. In playback the
 * half has just been played: write samples new samples to pcm before DMA returns
 * to it, one half later. In capture it holds samples new samples. */
typedef void (*sf_audprc_period_t)(void *user, int16_t *pcm, size_t samples);

typedef struct {
    /* Two periods in memory that DMA can reach, aligned to four bytes. samples is
     * a multiple of 4 up to 32764. Retain it until the stream stops. */
    int16_t *ring;
    size_t samples;
    sf_audprc_period_t period;
    void *user;
} sf_audprc_stream_t;

/* Task context. Open the codec for the same rate first: for 11025, 22050 and
 * 44100 Hz the sample clock is its PLL, for the other rates the crystal. */
sf_err_t sf_audprc_open(const sf_audprc_controller_t *controller, uint32_t sample_rate_hz,
                        sf_audprc_handle_t *out);

/* Each stream takes one lease from the DMA pool. Playback begins with a silent
 * ring. SF_ERR_BUSY for a direction that already runs. SF_ERR_TIMEOUT when the
 * equalizer does not report its cleared filters. */
sf_err_t sf_audprc_start_playback(sf_audprc_handle_t prc, const sf_audprc_stream_t *stream);
sf_err_t sf_audprc_start_capture(sf_audprc_handle_t prc, const sf_audprc_stream_t *stream);
/* No period callback runs after the return. */
sf_err_t sf_audprc_stop_playback(sf_audprc_handle_t prc);
sf_err_t sf_audprc_stop_capture(sf_audprc_handle_t prc);

/* Task context. Copies stages sections of SF_AUDPRC_EQ_WORDS words each for the
 * next playback streams, which then start from cleared filters on both sides of
 * the codec. 0 stages bypass the equalizer, as after open. SF_ERR_BUSY while
 * playback runs. SF_ERR_INVALID_ARG for more sections than the chip has or a
 * word beyond 24 bits. */
sf_err_t sf_audprc_set_equalizer(sf_audprc_handle_t prc, const uint32_t *words, size_t stages);

/* How often the rings started over because a period interrupt came more than a
 * period late. Each time costs up to two periods of sound. */
uint32_t sf_audprc_restarts(sf_audprc_handle_t prc);

/* SF_ERR_BUSY while a stream runs. */
sf_err_t sf_audprc_close(sf_audprc_handle_t prc);

#ifdef __cplusplus
}
#endif
#endif
