#include "components/audio/irq.h"
#include "components/audio/queue.h"

static void convert(int16_t *out, unsigned out_channels, const int16_t *in, unsigned in_channels,
                    uint32_t frames)
{
    if (out_channels == in_channels) {
        memcpy(out, in, (size_t)frames * in_channels * sizeof(*in));
        return;
    }
    for (; frames; --frames, in += in_channels) {
        if (out_channels == 1) {
            *out++ = (int16_t)((in[0] + in[1]) / 2);
        } else {
            *out++ = in[0];
            *out++ = in[0];
        }
    }
}

static void capture(void *user, const int16_t *pcm, size_t frames)
{
    sf_audio_input_t *input = user;
    const unsigned channels = input->format.channels;
    for (sf_audio_reader_t *reader = input->readers; reader; reader = reader->next) {
        sf_audio_queue_t *queue = &reader->queue;
        uint32_t space = sf_audio_queue_free(queue);
        uint32_t count = frames < space ? (uint32_t)frames : space;
        uint32_t head = atomic_load_explicit(&queue->head, memory_order_relaxed);
        uint32_t first = sf_audio_queue_run(queue, head, count);
        convert(queue->data + (size_t)head * queue->channels, queue->channels, pcm, channels,
                first);
        convert(queue->data, queue->channels, pcm + (size_t)first * channels, channels,
                count - first);
        atomic_store_explicit(&queue->head, sf_audio_queue_step(queue, head, count),
                              memory_order_release);
        /* A full queue loses the end of the period. */
        atomic_store(&reader->dropped, atomic_load(&reader->dropped) + ((uint32_t)frames - count));
        if (count) {
            sf_sem_give(&reader->data);
        }
    }
}

sf_err_t sf_audio_input_open(sf_audio_input_t *input, const sf_audio_source_t *source,
                             const sf_audio_format_t *format)
{
    if (!input || !source || !source->start || !source->stop || !sf_audio_valid_format(format)) {
        return SF_ERR_INVALID_ARG;
    }
    if (input->open) {
        return SF_ERR_BUSY;
    }
    *input = (sf_audio_input_t){.source = *source, .format = *format};
    sf_err_t err = source->start(source->context, format, capture, input);
    input->open = err == SF_OK;
    return err;
}

sf_err_t sf_audio_input_close(sf_audio_input_t *input)
{
    if (!input) {
        return SF_ERR_INVALID_ARG;
    }
    if (!input->open) {
        return SF_ERR_INVALID_STATE;
    }
    if (input->readers) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = input->source.stop(input->source.context);
    if (err == SF_OK) {
        input->open = false;
    }
    return err;
}

sf_err_t sf_audio_reader_open(sf_audio_input_t *input, const sf_audio_reader_config_t *config,
                              sf_audio_reader_t *reader)
{
    if (!input || !config || !reader || !sf_audio_valid_format(&config->format)) {
        return SF_ERR_INVALID_ARG;
    }
    if (!input->open) {
        return SF_ERR_INVALID_STATE;
    }
    if (reader->input) {
        return SF_ERR_BUSY;
    }
    if (config->format.rate_hz != input->format.rate_hz) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!sf_audio_queue_init(&reader->queue, config->buffer, config->frames,
                             config->format.channels)) {
        return SF_ERR_INVALID_ARG;
    }
    if (!sf_sem_init(&reader->data, 0, 1)) {
        return SF_ERR_NO_MEM;
    }
    reader->input = input;
    reader->dropped = 0;
    uint32_t mask = sf_audio_irq_save();
    reader->next = input->readers;
    input->readers = reader;
    sf_audio_irq_restore(mask);
    return SF_OK;
}

sf_err_t sf_audio_reader_read(sf_audio_reader_t *reader, int16_t *pcm, size_t frames,
                              uint32_t wait_ms, size_t *read)
{
    if (read) {
        *read = 0;
    }
    if (!reader || !pcm) {
        return SF_ERR_INVALID_ARG;
    }
    if (!reader->input) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = SF_OK;
    size_t done = 0;
    for (;;) {
        done +=
            sf_audio_queue_get(&reader->queue, pcm + done * reader->queue.channels, frames - done);
        if (done == frames) {
            break;
        }
        if (!sf_sem_take(&reader->data, wait_ms)) {
            err = SF_ERR_TIMEOUT;
            break;
        }
    }
    if (read) {
        *read = done;
    }
    return err;
}

sf_err_t sf_audio_reader_get_status(const sf_audio_reader_t *reader,
                                    sf_audio_reader_status_t *status)
{
    if (!reader || !status) {
        return SF_ERR_INVALID_ARG;
    }
    if (!reader->input) {
        return SF_ERR_INVALID_STATE;
    }
    status->queued = sf_audio_queue_used(&reader->queue);
    status->dropped = reader->dropped;
    return SF_OK;
}

sf_err_t sf_audio_reader_close(sf_audio_reader_t *reader)
{
    if (!reader) {
        return SF_ERR_INVALID_ARG;
    }
    if (!reader->input) {
        return SF_ERR_INVALID_STATE;
    }
    uint32_t mask = sf_audio_irq_save();
    for (sf_audio_reader_t **link = &reader->input->readers; *link; link = &(*link)->next) {
        if (*link == reader) {
            *link = reader->next;
            break;
        }
    }
    sf_audio_irq_restore(mask);
    sf_sem_deinit(&reader->data);
    memset(reader, 0, sizeof(*reader));
    return SF_OK;
}
