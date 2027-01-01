#ifndef SF_AUDIO_QUEUE_H
#define SF_AUDIO_QUEUE_H

#include "components/audio/audio.h"
#include <string.h>

static inline bool sf_audio_valid_format(const sf_audio_format_t *format)
{
    return format && format->rate_hz && (format->channels == 1 || format->channels == 2);
}

static inline bool sf_audio_queue_init(sf_audio_queue_t *queue, int16_t *data, size_t frames,
                                       uint8_t channels)
{
    if (!data || frames < 2 || frames > UINT32_MAX / 2) {
        return false;
    }
    queue->data = data;
    queue->frames = (uint32_t)frames;
    queue->channels = channels;
    atomic_store(&queue->head, 0);
    atomic_store(&queue->tail, 0);
    return true;
}

static inline uint32_t sf_audio_queue_used(const sf_audio_queue_t *queue)
{
    uint32_t head = atomic_load_explicit(&queue->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_acquire);
    return head >= tail ? head - tail : head + queue->frames - tail;
}

static inline uint32_t sf_audio_queue_free(const sf_audio_queue_t *queue)
{
    return queue->frames - 1 - sf_audio_queue_used(queue);
}

/* The index that follows count frames after index. count is below frames. */
static inline uint32_t sf_audio_queue_step(const sf_audio_queue_t *queue, uint32_t index,
                                           uint32_t count)
{
    index += count;
    return index >= queue->frames ? index - queue->frames : index;
}

/* Frames that lie in one piece from index on, at most count. */
static inline uint32_t sf_audio_queue_run(const sf_audio_queue_t *queue, uint32_t index,
                                          uint32_t count)
{
    uint32_t run = queue->frames - index;
    return count < run ? count : run;
}

/* Producer in task context. Returns the frames that fit. */
static inline size_t sf_audio_queue_put(sf_audio_queue_t *queue, const int16_t *pcm, size_t frames)
{
    uint32_t space = sf_audio_queue_free(queue);
    uint32_t count = frames < space ? (uint32_t)frames : space;
    uint32_t head = atomic_load_explicit(&queue->head, memory_order_relaxed);
    uint32_t first = sf_audio_queue_run(queue, head, count);
    size_t width = queue->channels * sizeof(*pcm);
    memcpy(queue->data + (size_t)head * queue->channels, pcm, first * width);
    memcpy(queue->data, pcm + (size_t)first * queue->channels, (count - first) * width);
    atomic_store_explicit(&queue->head, sf_audio_queue_step(queue, head, count),
                          memory_order_release);
    return count;
}

/* Consumer in task context. Returns the frames that were there. */
static inline size_t sf_audio_queue_get(sf_audio_queue_t *queue, int16_t *pcm, size_t frames)
{
    uint32_t used = sf_audio_queue_used(queue);
    uint32_t count = frames < used ? (uint32_t)frames : used;
    uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
    uint32_t first = sf_audio_queue_run(queue, tail, count);
    size_t width = queue->channels * sizeof(*pcm);
    memcpy(pcm, queue->data + (size_t)tail * queue->channels, first * width);
    memcpy(pcm + (size_t)first * queue->channels, queue->data, (count - first) * width);
    atomic_store_explicit(&queue->tail, sf_audio_queue_step(queue, tail, count),
                          memory_order_release);
    return count;
}

#endif
