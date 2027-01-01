#ifndef SF_AUDIO_H
#define SF_AUDIO_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Signed 16-bit PCM in native byte order. A frame holds one sample per channel,
 * left first. */
typedef struct {
    uint32_t rate_hz;
    uint8_t channels; /* 1 or 2. */
} sf_audio_format_t;

/* Gains are hundredths of a decibel: -600 halves the amplitude. */
enum { SF_AUDIO_GAIN_UNITY = 0, SF_AUDIO_GAIN_MUTE = INT16_MIN };

/* ---- Endpoints -------------------------------------------------------------
 * An endpoint is a device that plays or records periods of frames at its own
 * pace: the codec of the chip, an I2S link, an encoder. It calls back once per
 * period, on hardware from an interrupt at NVIC priority 5. A period is a few
 * milliseconds long, and the endpoint chooses its length. */

/* Write exactly frames frames to pcm. */
typedef void (*sf_audio_render_t)(void *user, int16_t *pcm, size_t frames);
/* Read exactly frames frames from pcm. The memory is reused after the return. */
typedef void (*sf_audio_capture_t)(void *user, const int16_t *pcm, size_t frames);

/* Borrowed view of an open playback device. Keep the device and its storage
 * alive while an output uses it. */
typedef struct {
    void *context;
    /* Begin to call render. SF_ERR_NOT_SUPPORTED for a format that the device
     * cannot play. */
    sf_err_t (*start)(void *context, const sf_audio_format_t *format, sf_audio_render_t render,
                      void *user);
    /* No render call runs or starts after the return. */
    sf_err_t (*stop)(void *context);
    /* Optional volume of the device itself. Without it the output scales samples. */
    sf_err_t (*set_gain)(void *context, int16_t gain);
    /* How many more render calls pass until a rendered period has been played to
     * its end: 2 for a ring of two periods. Drain waits for them. */
    uint8_t delay_periods;
} sf_audio_sink_t;

/* Borrowed view of an open recording device. */
typedef struct {
    void *context;
    sf_err_t (*start)(void *context, const sf_audio_format_t *format, sf_audio_capture_t capture,
                      void *user);
    sf_err_t (*stop)(void *context);
} sf_audio_source_t;

/* ---- Playback ---------------------------------------------------------------
 * An output runs one sink and mixes the tracks that are open on it. A track is a
 * queue of frames with its own gain. Every object below is storage of the caller:
 * zero-initialize it, keep it at a stable address and pass it to open. */
typedef struct sf_audio_output sf_audio_output_t;
typedef struct sf_audio_track sf_audio_track_t;

/* Task context. Starts the sink, which then plays silence until a track has
 * frames. The view is copied. */
sf_err_t sf_audio_output_open(sf_audio_output_t *output, const sf_audio_sink_t *sink,
                              const sf_audio_format_t *format);
/* Volume of everything this output plays, at most SF_AUDIO_GAIN_UNITY unless the
 * sink accepts more. A change takes one period without a click. */
sf_err_t sf_audio_output_set_gain(sf_audio_output_t *output, int16_t gain);
/* Stops the sink. SF_ERR_BUSY while a track is open. */
sf_err_t sf_audio_output_close(sf_audio_output_t *output);

typedef struct {
    /* The rate of the output. One channel plays on both sides of a stereo output,
     * and two channels are averaged for a mono output. */
    sf_audio_format_t format;
    int16_t *buffer; /* Queue storage for frames * channels samples. */
    size_t frames;   /* At least 2. The queue holds one frame less. */
    /* The track begins to play when this many frames are queued, and again after
     * it ran empty. 0 selects half of the queue. */
    size_t start_frames;
    int16_t gain; /* At most SF_AUDIO_GAIN_UNITY. */
    /* While this track plays, every track of a lower priority is turned down by
     * duck. 0 leaves the others as they are and SF_AUDIO_GAIN_MUTE silences them. */
    uint8_t priority;
    int16_t duck;
} sf_audio_track_config_t;

typedef struct {
    size_t queued;      /* Frames that wait in the queue. */
    uint32_t underruns; /* Times the queue ran empty while playing. */
    bool playing;
} sf_audio_track_status_t;

/* Task context. One task at a time operates a track. Different tracks and the
 * output are independent of each other. */
sf_err_t sf_audio_track_open(sf_audio_output_t *output, const sf_audio_track_config_t *config,
                             sf_audio_track_t *track);
/* Queue frames. Sleeps while the queue is full, for at most wait_ms without any
 * progress, then returns SF_ERR_TIMEOUT. written, if not NULL, receives the
 * number of frames that were queued in either case. */
sf_err_t sf_audio_track_write(sf_audio_track_t *track, const int16_t *pcm, size_t frames,
                              uint32_t wait_ms, size_t *written);
/* Play what is queued, also below start_frames, and return when the sink has
 * played the last frame. The end of a stream is no underrun. */
sf_err_t sf_audio_track_drain(sf_audio_track_t *track, uint32_t wait_ms);
/* Drop what is queued. */
sf_err_t sf_audio_track_flush(sf_audio_track_t *track);
/* A paused track fades out within one period and keeps its queue. */
sf_err_t sf_audio_track_pause(sf_audio_track_t *track, bool paused);
sf_err_t sf_audio_track_set_gain(sf_audio_track_t *track, int16_t gain);
sf_err_t sf_audio_track_get_status(const sf_audio_track_t *track, sf_audio_track_status_t *status);
/* Drops what is queued. Drain first to play it. */
sf_err_t sf_audio_track_close(sf_audio_track_t *track);

/* ---- Recording --------------------------------------------------------------
 * An input runs one source and copies every period to the readers that are open
 * on it. Each reader has its own queue, so a slow reader loses only its own
 * frames. */
typedef struct sf_audio_input sf_audio_input_t;
typedef struct sf_audio_reader sf_audio_reader_t;

sf_err_t sf_audio_input_open(sf_audio_input_t *input, const sf_audio_source_t *source,
                             const sf_audio_format_t *format);
/* Stops the source. SF_ERR_BUSY while a reader is open. */
sf_err_t sf_audio_input_close(sf_audio_input_t *input);

typedef struct {
    sf_audio_format_t format; /* The rate of the input. Channels convert as for a track. */
    int16_t *buffer;
    size_t frames; /* At least 2. The queue holds one frame less. */
} sf_audio_reader_config_t;

typedef struct {
    size_t queued;
    uint32_t dropped; /* Frames lost because the queue was full. */
} sf_audio_reader_status_t;

sf_err_t sf_audio_reader_open(sf_audio_input_t *input, const sf_audio_reader_config_t *config,
                              sf_audio_reader_t *reader);
/* Take frames. Sleeps while the queue is empty, for at most wait_ms without any
 * progress, then returns SF_ERR_TIMEOUT. read, if not NULL, receives the number of
 * frames that were copied in either case. */
sf_err_t sf_audio_reader_read(sf_audio_reader_t *reader, int16_t *pcm, size_t frames,
                              uint32_t wait_ms, size_t *read);
sf_err_t sf_audio_reader_get_status(const sf_audio_reader_t *reader,
                                    sf_audio_reader_status_t *status);
sf_err_t sf_audio_reader_close(sf_audio_reader_t *reader);

#ifdef __cplusplus
}
#endif

/* The layout of the objects above. Only their size matters to a caller. */
#include "components/audio/state.h"

#endif
