#include "components/audio/irq.h"
#include "components/audio/queue.h"

/* Gains are Q15. A level is the gain that the last frame played with, with
 * eight more fraction bits so that it can move a little with every frame. */
enum { UNITY = 32768, LEVEL_SHIFT = 8, MUTE_STEPS = 192 };

static int32_t to_q15(int16_t gain)
{
    if (gain >= 0) {
        return UNITY;
    }
    /* Half decibel steps, down to -96 dB. */
    uint32_t steps = ((uint32_t)(-(int32_t)gain) + 25) / 50;
    if (steps >= MUTE_STEPS) {
        return 0;
    }
    uint64_t value = 1u << 30;
    while (steps--) {
        value = value * 1013677647u >> 30; /* 10^(-0.5 / 20) */
    }
    return (int32_t)(value >> 15);
}

static inline int16_t clip(int32_t value)
{
    return value > INT16_MAX ? INT16_MAX : value < INT16_MIN ? INT16_MIN : (int16_t)value;
}

/* Add frames of in to out. The gain moves by step with every frame. */
static void mix(int16_t *out, unsigned out_channels, const int16_t *in, unsigned in_channels,
                uint32_t frames, int32_t *level, int32_t step)
{
    for (; frames; --frames) {
        int32_t gain = *level >> LEVEL_SHIFT;
        *level += step;
        int32_t left = in[0], right = in[in_channels - 1];
        in += in_channels;
        if (out_channels == 1) {
            *out = clip(*out + (((left + right) / 2 * gain) >> 15));
            ++out;
        } else {
            out[0] = clip(out[0] + ((left * gain) >> 15));
            out[1] = clip(out[1] + ((right * gain) >> 15));
            out += 2;
        }
    }
}

/* The lowest gain that a playing track of a higher priority asks for. */
static int32_t ducking(const sf_audio_output_t *output, const sf_audio_track_t *track)
{
    int32_t gain = UNITY;
    for (const sf_audio_track_t *other = output->tracks; other; other = other->next) {
        if (other->priority > track->priority && other->playing && !other->paused &&
            other->duck < gain) {
            gain = other->duck;
        }
    }
    return gain;
}

static void play(sf_audio_output_t *output, sf_audio_track_t *track, int16_t *pcm, uint32_t frames,
                 uint32_t period)
{
    bool paused = track->paused;
    if (paused && !track->level) {
        return; /* Faded out. The queue waits. */
    }
    sf_audio_queue_t *queue = &track->queue;
    int32_t target = paused ? 0 : ((track->gain * ducking(output, track)) >> 15) << LEVEL_SHIFT;
    uint32_t queued = sf_audio_queue_used(queue);
    uint32_t count = queued < frames ? queued : frames;
    if (count) {
        int32_t step = (target - track->level) / (int32_t)count;
        uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
        uint32_t first = sf_audio_queue_run(queue, tail, count);
        unsigned channels = output->format.channels;
        mix(pcm, channels, queue->data + (size_t)tail * queue->channels, queue->channels, first,
            &track->level, step);
        mix(pcm + (size_t)first * channels, channels, queue->data, queue->channels, count - first,
            &track->level, step);
        track->level = target;
        atomic_store(&track->last, period);
        atomic_store_explicit(&queue->tail, sf_audio_queue_step(queue, tail, count),
                              memory_order_release);
    }
    if (count < frames) {
        /* Ran empty. Gather start_frames again before the next sound. */
        track->playing = false;
        track->level = 0;
        if (!track->draining) {
            atomic_store(&track->underruns, atomic_load(&track->underruns) + 1);
        }
    }
    sf_sem_give(&track->space);
}

static void render(void *user, int16_t *pcm, size_t frames)
{
    sf_audio_output_t *output = user;
    const unsigned channels = output->format.channels;
    /* Only this callback counts. A plain store needs no exclusive access. */
    const uint32_t period = atomic_load(&output->periods) + 1;
    atomic_store(&output->periods, period);
    memset(pcm, 0, frames * channels * sizeof(*pcm));
    /* Settle who plays first, so that ducking sees every track of this period. */
    for (sf_audio_track_t *track = output->tracks; track; track = track->next) {
        uint32_t queued = sf_audio_queue_used(&track->queue);
        if (!track->playing && queued && (queued >= track->start_frames || track->draining)) {
            track->playing = true;
        }
    }
    for (sf_audio_track_t *track = output->tracks; track; track = track->next) {
        if (track->playing) {
            play(output, track, pcm, (uint32_t)frames, period);
        } else if (track->draining) {
            sf_sem_give(&track->space); /* The device plays the end of the track. */
        }
    }
    int32_t target = output->gain << LEVEL_SHIFT;
    if (output->level == target && output->gain == UNITY) {
        return;
    }
    int32_t step = (target - output->level) / (int32_t)frames;
    for (size_t i = 0; i < frames; ++i) {
        int32_t gain = output->level >> LEVEL_SHIFT;
        output->level += step;
        for (unsigned channel = 0; channel < channels; ++channel, ++pcm) {
            *pcm = (int16_t)((*pcm * gain) >> 15);
        }
    }
    output->level = target;
}

sf_err_t sf_audio_output_open(sf_audio_output_t *output, const sf_audio_sink_t *sink,
                              const sf_audio_format_t *format)
{
    if (!output || !sink || !sink->start || !sink->stop || !sf_audio_valid_format(format)) {
        return SF_ERR_INVALID_ARG;
    }
    if (output->open) {
        return SF_ERR_BUSY;
    }
    *output = (sf_audio_output_t){
        .sink = *sink,
        .format = *format,
        .gain = UNITY,
        .level = UNITY << LEVEL_SHIFT,
    };
    sf_err_t err = sink->start(sink->context, format, render, output);
    output->open = err == SF_OK;
    return err;
}

sf_err_t sf_audio_output_set_gain(sf_audio_output_t *output, int16_t gain)
{
    if (!output) {
        return SF_ERR_INVALID_ARG;
    }
    if (!output->open) {
        return SF_ERR_INVALID_STATE;
    }
    if (output->sink.set_gain) {
        return output->sink.set_gain(output->sink.context, gain);
    }
    output->gain = to_q15(gain);
    return SF_OK;
}

sf_err_t sf_audio_output_close(sf_audio_output_t *output)
{
    if (!output) {
        return SF_ERR_INVALID_ARG;
    }
    if (!output->open) {
        return SF_ERR_INVALID_STATE;
    }
    if (output->tracks) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = output->sink.stop(output->sink.context);
    if (err == SF_OK) {
        output->open = false;
    }
    return err;
}

sf_err_t sf_audio_track_open(sf_audio_output_t *output, const sf_audio_track_config_t *config,
                             sf_audio_track_t *track)
{
    if (!output || !config || !track || !sf_audio_valid_format(&config->format) ||
        config->start_frames >= config->frames) {
        return SF_ERR_INVALID_ARG;
    }
    if (!output->open) {
        return SF_ERR_INVALID_STATE;
    }
    if (track->output) {
        return SF_ERR_BUSY;
    }
    if (config->format.rate_hz != output->format.rate_hz) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!sf_audio_queue_init(&track->queue, config->buffer, config->frames,
                             config->format.channels)) {
        return SF_ERR_INVALID_ARG;
    }
    if (!sf_sem_init(&track->space, 0, 1)) {
        return SF_ERR_NO_MEM;
    }
    track->output = output;
    track->start_frames =
        (uint32_t)(config->start_frames ? config->start_frames : config->frames / 2);
    track->gain = to_q15(config->gain);
    track->duck = to_q15(config->duck);
    track->level = 0;
    track->priority = config->priority;
    track->underruns = 0;
    /* As if its newest frame left the device long ago. */
    track->last = atomic_load(&output->periods) - UINT8_MAX;
    track->paused = track->draining = track->playing = false;
    uint32_t mask = sf_audio_irq_save();
    track->next = output->tracks;
    output->tracks = track;
    sf_audio_irq_restore(mask);
    return SF_OK;
}

sf_err_t sf_audio_track_write(sf_audio_track_t *track, const int16_t *pcm, size_t frames,
                              uint32_t wait_ms, size_t *written)
{
    if (written) {
        *written = 0;
    }
    if (!track || !pcm) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = SF_OK;
    size_t done = 0;
    for (;;) {
        done +=
            sf_audio_queue_put(&track->queue, pcm + done * track->queue.channels, frames - done);
        if (done == frames) {
            break;
        }
        if (!sf_sem_take(&track->space, wait_ms)) {
            err = SF_ERR_TIMEOUT;
            break;
        }
    }
    if (written) {
        *written = done;
    }
    return err;
}

sf_err_t sf_audio_track_drain(sf_audio_track_t *track, uint32_t wait_ms)
{
    if (!track) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = SF_OK;
    const sf_audio_output_t *output = track->output;
    track->draining = true;
    /* The callback gives the semaphore once per period while this waits. */
    while (sf_audio_queue_used(&track->queue) || track->playing ||
           atomic_load(&output->periods) - atomic_load(&track->last) < output->sink.delay_periods) {
        if (!sf_sem_take(&track->space, wait_ms)) {
            err = SF_ERR_TIMEOUT;
            break;
        }
    }
    track->draining = false;
    return err;
}

sf_err_t sf_audio_track_flush(sf_audio_track_t *track)
{
    if (!track) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    uint32_t mask = sf_audio_irq_save();
    atomic_store(&track->queue.tail, atomic_load(&track->queue.head));
    track->playing = false;
    track->level = 0;
    sf_audio_irq_restore(mask);
    return SF_OK;
}

sf_err_t sf_audio_track_pause(sf_audio_track_t *track, bool paused)
{
    if (!track) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    track->paused = paused;
    return SF_OK;
}

sf_err_t sf_audio_track_set_gain(sf_audio_track_t *track, int16_t gain)
{
    if (!track) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    uint32_t mask = sf_audio_irq_save();
    track->gain = to_q15(gain);
    sf_audio_irq_restore(mask);
    return SF_OK;
}

sf_err_t sf_audio_track_get_status(const sf_audio_track_t *track, sf_audio_track_status_t *status)
{
    if (!track || !status) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    status->queued = sf_audio_queue_used(&track->queue);
    status->underruns = track->underruns;
    status->playing = track->playing;
    return SF_OK;
}

sf_err_t sf_audio_track_close(sf_audio_track_t *track)
{
    if (!track) {
        return SF_ERR_INVALID_ARG;
    }
    if (!track->output) {
        return SF_ERR_INVALID_STATE;
    }
    uint32_t mask = sf_audio_irq_save();
    for (sf_audio_track_t **link = &track->output->tracks; *link; link = &(*link)->next) {
        if (*link == track) {
            *link = track->next;
            break;
        }
    }
    sf_audio_irq_restore(mask);
    sf_sem_deinit(&track->space);
    memset(track, 0, sizeof(*track));
    return SF_OK;
}
