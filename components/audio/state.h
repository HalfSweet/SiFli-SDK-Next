#ifndef SF_AUDIO_STATE_H
#define SF_AUDIO_STATE_H

/* Private to the audio component. Included by audio.h for the size of the
 * objects that a caller stores. */
#include "components/runtime/semaphore.h"
#include <stdatomic.h>

/* One task and one period callback share a queue without a lock: each side
 * moves only its own index. One frame stays free to tell full from empty. */
typedef struct {
    int16_t *data;
    uint32_t frames;
    uint8_t channels;
    _Atomic uint32_t head; /* Next frame to store. */
    _Atomic uint32_t tail; /* Next frame to take. */
} sf_audio_queue_t;

struct sf_audio_track {
    struct sf_audio_track *next;
    struct sf_audio_output *output;
    sf_audio_queue_t queue;
    sf_sem_t space; /* Given by the period callback after it took frames. */
    uint32_t start_frames;
    /* Q15 gains. The task sets the first two, the callback owns level. */
    int32_t gain;
    int32_t duck;
    int32_t level;
    _Atomic uint32_t underruns;
    _Atomic uint32_t last; /* The period that took the newest frame. */
    uint8_t priority;
    atomic_bool paused;
    atomic_bool draining;
    atomic_bool playing;
};

struct sf_audio_output {
    sf_audio_sink_t sink;
    sf_audio_format_t format;
    struct sf_audio_track *tracks;
    int32_t gain; /* Q15, applied here when the sink has no volume. */
    int32_t level;
    _Atomic uint32_t periods; /* Render calls so far. */
    bool open;
};

struct sf_audio_reader {
    struct sf_audio_reader *next;
    struct sf_audio_input *input;
    sf_audio_queue_t queue;
    sf_sem_t data; /* Given by the period callback after it stored frames. */
    _Atomic uint32_t dropped;
};

struct sf_audio_input {
    sf_audio_source_t source;
    sf_audio_format_t format;
    struct sf_audio_reader *readers;
    bool open;
};

#endif
