#include "components/audio/audio.h"
#include "components/audio/codec.h"
#include "components/dma/dma.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

enum { PERIOD = 16, NOT_LOCKED = 1000 };

/* The model reads this and answers a 1 with one late period interrupt. */
volatile uint32_t codec_injection;
extern const uint32_t app_dma_channels;

static _Alignas(4) int16_t playback[2 * PERIOD], capture[2 * PERIOD];
static int16_t queued[64], recorded[64], tone[80], heard[48];
static sf_audio_output_t output;
static sf_audio_input_t input;
static sf_audio_track_t track;
static sf_audio_reader_t reader;

static int duplex(void)
{
    sf_audio_codec_handle_t codec = NULL;
    sf_audio_codec_config_t config = {.rate_hz = 44000, .playback = playback, 2 * PERIOD};
    CHECK(sf_audio_codec_open(&config, &codec) == SF_ERR_NOT_SUPPORTED);
    config.rate_hz = 16000;
    config.playback = NULL;
    CHECK(sf_audio_codec_open(&config, &codec) == SF_ERR_INVALID_ARG);
    config.playback = playback;
    config.capture = capture;
    config.capture_samples = 2 * PERIOD;
    CHECK(sf_audio_codec_open(&config, &codec) == SF_OK);
    CHECK(sf_audio_codec_open(&config, &codec) == SF_ERR_BUSY);

    const sf_audio_format_t mono = {16000, 1}, stereo = {16000, 2}, slow = {8000, 1};
    const sf_audio_sink_t *sink = sf_audio_codec_sink(codec);
    const sf_audio_source_t *source = sf_audio_codec_source(codec);
    CHECK(sink && source);
    CHECK(sf_audio_output_open(&output, sink, &stereo) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_audio_output_open(&output, sink, &slow) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_audio_output_open(&output, sink, &mono) == SF_OK);
    CHECK(sf_audio_input_open(&input, source, &slow) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_audio_input_open(&input, source, &mono) == SF_OK);

    /* 80 frames through a queue of 63: the write waits for the period interrupts. */
    const sf_audio_track_config_t voice = {
        .format = mono, .buffer = queued, .frames = 64, .start_frames = PERIOD};
    CHECK(sf_audio_track_open(&output, &voice, &track) == SF_OK);
    for (int i = 0; i < 80; ++i) {
        tone[i] = (int16_t)(1000 + i);
    }
    size_t done = 0;
    CHECK(sf_audio_track_write(&track, tone, 80, 100, &done) == SF_OK && done == 80);
    CHECK(sf_audio_track_drain(&track, 100) == SF_OK);
    sf_audio_track_status_t playing;
    CHECK(sf_audio_track_get_status(&track, &playing) == SF_OK);
    CHECK(!playing.queued && !playing.underruns && !playing.playing);

    /* The model records a counter. */
    const sf_audio_reader_config_t ear = {.format = mono, .buffer = recorded, .frames = 64};
    CHECK(sf_audio_reader_open(&input, &ear, &reader) == SF_OK);
    CHECK(sf_audio_reader_read(&reader, heard, 48, 100, &done) == SF_OK && done == 48);
    for (int i = 1; i < 48; ++i) {
        CHECK(heard[i] == heard[i - 1] + 1);
    }
    sf_sleep_ms(10);
    sf_audio_reader_status_t listening;
    CHECK(sf_audio_reader_get_status(&reader, &listening) == SF_OK);
    CHECK(listening.queued == 63 && listening.dropped);

    CHECK(sf_audio_output_set_gain(&output, -1250) == SF_OK);
    CHECK(sf_audio_output_set_gain(&output, SF_AUDIO_GAIN_MUTE) == SF_OK);
    CHECK(sf_audio_output_set_gain(&output, 300) == SF_OK);
    CHECK(sf_audio_codec_set_mic_gain(codec, 3050) == SF_ERR_INVALID_ARG);
    CHECK(sf_audio_codec_set_mic_gain(codec, 600) == SF_OK);

    CHECK(sf_audio_codec_restarts(codec) == 0);
    codec_injection = 1;
    CHECK(sf_audio_track_write(&track, tone, 48, 100, &done) == SF_OK && done == 48);
    CHECK(sf_audio_track_drain(&track, 100) == SF_OK);
    CHECK(sf_audio_codec_restarts(codec) == 1);

    CHECK(sf_audio_codec_close(codec) == SF_ERR_BUSY);
    CHECK(sf_audio_output_close(&output) == SF_ERR_BUSY);
    CHECK(sf_audio_track_close(&track) == SF_OK);
    CHECK(sf_audio_output_close(&output) == SF_OK);
    CHECK(sf_audio_codec_close(codec) == SF_ERR_BUSY);
    CHECK(sf_audio_reader_close(&reader) == SF_OK);
    CHECK(sf_audio_input_close(&input) == SF_OK);
    CHECK(sf_audio_codec_close(codec) == SF_OK);
    CHECK(!sf_audio_codec_sink(codec));
    CHECK(sf_audio_codec_close(codec) == SF_ERR_INVALID_STATE);
    return 0;
}

/* The rates of the 44.1 kHz family run from the audio PLL. */
static int pll(void)
{
    sf_audio_codec_handle_t codec = NULL;
    const sf_audio_codec_config_t config = {.rate_hz = 44100, .playback = playback, 2 * PERIOD};
    sf_err_t err = sf_audio_codec_open(&config, &codec);
    if (err == SF_ERR_TIMEOUT) {
        return NOT_LOCKED;
    }
    CHECK(err == SF_OK);
    CHECK(!sf_audio_codec_source(codec));
    CHECK(sf_audio_codec_set_mic_gain(codec, 0) == SF_ERR_INVALID_STATE);
    const sf_audio_format_t mono = {44100, 1};
    CHECK(sf_audio_output_open(&output, sf_audio_codec_sink(codec), &mono) == SF_OK);
    sf_sleep_ms(4);
    CHECK(sf_audio_output_close(&output) == SF_OK);
    CHECK(sf_audio_codec_close(codec) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    CHECK(sf_dma_init(app_dma_channels) == SF_OK);
    int failed = duplex();
    return failed ? failed : pll();
}
