#include "components/audio/audio.h"
#include "components/audio/codec.h"
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/runtime/api.h"

/* 16 kHz mono in periods of 10 ms. The task moves blocks of 100 ms. */
enum { RATE = 16000, PERIOD = RATE / 100, BLOCK = RATE / 10 };

extern const uint32_t app_dma_channels;

static _Alignas(4) int16_t playback[2 * PERIOD], capture[2 * PERIOD];
static int16_t music_queue[2 * BLOCK], chime_queue[2 * BLOCK + 1], ear_queue[2 * BLOCK];
static int16_t block[2 * BLOCK];
static sf_audio_output_t speaker;
static sf_audio_input_t microphone;
static sf_audio_track_t music, chime;
static sf_audio_reader_t ear;

/* A sine of amplitude 8000 with 32 steps per turn. */
static int16_t sine(unsigned phase)
{
    static const int16_t quarter[] = {0, 1561, 3061, 4445, 5657, 6652, 7391, 7846, 8000};
    unsigned step = phase & 15;
    int16_t value = quarter[step <= 8 ? step : 16 - step];
    return phase & 16 ? (int16_t)-value : value;
}

static sf_err_t start(sf_audio_codec_handle_t *codec)
{
    const sf_audio_codec_config_t config = {
        .rate_hz = RATE,
        .playback = playback,
        .playback_samples = 2 * PERIOD,
        .capture = capture,
        .capture_samples = 2 * PERIOD,
    };
    const sf_audio_format_t mono = {RATE, 1};
    sf_err_t err = sf_dma_init(app_dma_channels);
    if (err == SF_OK) {
        err = sf_audio_codec_open(&config, codec);
    }
    if (err == SF_OK) {
        err = sf_audio_output_open(&speaker, sf_audio_codec_sink(*codec), &mono);
    }
    if (err == SF_OK) {
        err = sf_audio_input_open(&microphone, sf_audio_codec_source(*codec), &mono);
    }
    if (err == SF_OK) {
        const sf_audio_track_config_t config = {
            .format = mono, .buffer = music_queue, .frames = 2 * BLOCK, .gain = -600};
        err = sf_audio_track_open(&speaker, &config, &music);
    }
    if (err == SF_OK) {
        /* While the chime sounds, the music plays 12 dB lower. */
        const sf_audio_track_config_t config = {.format = mono,
                                                .buffer = chime_queue,
                                                .frames = 2 * BLOCK + 1,
                                                .priority = 1,
                                                .duck = -1200};
        err = sf_audio_track_open(&speaker, &config, &chime);
    }
    if (err == SF_OK) {
        const sf_audio_reader_config_t config = {
            .format = mono, .buffer = ear_queue, .frames = 2 * BLOCK};
        err = sf_audio_reader_open(&microphone, &config, &ear);
    }
    return err;
}

int sf_app_main(void)
{
    sf_audio_codec_handle_t codec = NULL;
    sf_err_t err = start(&codec);
    if (err != SF_OK) {
        SF_LOGE("audio", "Cannot start: %d", (int)err);
        return err;
    }
    /* A board with a speaker amplifier turns it on here. */
    (void)sf_audio_output_set_gain(&speaker, -1200);

    unsigned phase = 0;
    for (unsigned second = 0;; ++second) {
        if (second % 3 == 0) {
            /* 200 ms at 1 kHz. The queue is empty, so nothing waits. */
            for (unsigned i = 0; i < 2 * BLOCK; ++i) {
                block[i] = sine(2 * i);
            }
            (void)sf_audio_track_write(&chime, block, 2 * BLOCK, 0, NULL);
        }
        int peak = 0;
        for (unsigned part = 0; part < 10; ++part) {
            /* 500 Hz. The write returns as the speaker takes the frames. */
            for (unsigned i = 0; i < BLOCK; ++i) {
                block[i] = sine(phase++);
            }
            (void)sf_audio_track_write(&music, block, BLOCK, 1000, NULL);
            size_t count = 0;
            (void)sf_audio_reader_read(&ear, block, BLOCK, 0, &count);
            for (size_t i = 0; i < count; ++i) {
                int level = block[i] < 0 ? -block[i] : block[i];
                peak = level > peak ? level : peak;
            }
        }
        sf_audio_track_status_t status;
        (void)sf_audio_track_get_status(&music, &status);
        SF_LOGI("audio", "%u s: microphone peak %d, %u underruns, %u restarts", second + 1, peak,
                (unsigned)status.underruns, (unsigned)sf_audio_codec_restarts(codec));
    }
}
