/* Drive outputs and inputs through endpoints that the test clocks by hand. */
#include "components/audio/audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

enum { RATE = 16000, PERIOD = 8 };

typedef struct {
    sf_audio_format_t format;
    sf_audio_render_t render;
    sf_audio_capture_t capture;
    void *user;
    int16_t gain;
    sf_err_t fail;
} device_t;

static sf_err_t start_sink(void *context, const sf_audio_format_t *format, sf_audio_render_t render,
                           void *user)
{
    device_t *device = context;
    if (device->fail != SF_OK) {
        return device->fail;
    }
    device->format = *format;
    device->render = render;
    device->user = user;
    return SF_OK;
}

static sf_err_t start_source(void *context, const sf_audio_format_t *format,
                             sf_audio_capture_t capture, void *user)
{
    device_t *device = context;
    device->format = *format;
    device->capture = capture;
    device->user = user;
    return SF_OK;
}

static sf_err_t stop(void *context)
{
    device_t *device = context;
    if (device->fail != SF_OK) {
        return device->fail;
    }
    device->render = NULL;
    device->capture = NULL;
    return SF_OK;
}

static sf_err_t set_gain(void *context, int16_t gain)
{
    ((device_t *)context)->gain = gain;
    return SF_OK;
}

static int16_t period[2 * PERIOD];

/* One period of the sink. Returns the first sample. */
static int16_t tick(device_t *device)
{
    memset(period, 0x55, sizeof(period));
    device->render(device->user, period, PERIOD);
    return period[0];
}

static void fill(int16_t *pcm, size_t samples, int16_t value)
{
    for (size_t i = 0; i < samples; ++i) {
        pcm[i] = value;
    }
}

static bool all(size_t samples, int16_t value)
{
    for (size_t i = 0; i < samples; ++i) {
        if (period[i] != value) {
            return false;
        }
    }
    return true;
}

static void test_track(void)
{
    device_t device = {0};
    const sf_audio_sink_t sink = {&device, start_sink, stop, NULL, .delay_periods = 2};
    const sf_audio_format_t mono = {RATE, 1};
    sf_audio_output_t output = {0};
    sf_audio_track_t track = {0};
    sf_audio_track_status_t status;
    static int16_t queue[32], pcm[64];
    size_t written = 99;

    CHECK(sf_audio_output_open(&output, NULL, &mono) == SF_ERR_INVALID_ARG);
    CHECK(sf_audio_output_open(&output, &sink, &(sf_audio_format_t){RATE, 3}) ==
          SF_ERR_INVALID_ARG);
    CHECK(sf_audio_output_close(&output) == SF_ERR_INVALID_STATE);
    device.fail = SF_ERR_NOT_SUPPORTED;
    CHECK(sf_audio_output_open(&output, &sink, &mono) == SF_ERR_NOT_SUPPORTED);
    device.fail = SF_OK;
    CHECK(sf_audio_output_open(&output, &sink, &mono) == SF_OK);
    CHECK(sf_audio_output_open(&output, &sink, &mono) == SF_ERR_BUSY);
    CHECK(device.format.rate_hz == RATE && device.format.channels == 1);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));

    sf_audio_track_config_t config = {.format = {8000, 1}, .buffer = queue, .frames = 32};
    CHECK(sf_audio_track_write(&track, pcm, 1, 0, NULL) == SF_ERR_INVALID_STATE);
    CHECK(sf_audio_track_open(&output, &config, &track) == SF_ERR_NOT_SUPPORTED);
    config.format.rate_hz = RATE;
    config.start_frames = 32;
    CHECK(sf_audio_track_open(&output, &config, &track) == SF_ERR_INVALID_ARG);
    config.start_frames = 0;
    config.frames = 1;
    CHECK(sf_audio_track_open(&output, &config, &track) == SF_ERR_INVALID_ARG);
    config.frames = 32;
    CHECK(sf_audio_track_open(&output, &config, &track) == SF_OK);
    CHECK(sf_audio_track_open(&output, &config, &track) == SF_ERR_BUSY);
    CHECK(sf_audio_output_close(&output) == SF_ERR_BUSY);

    /* Nothing plays below half of the queue. */
    fill(pcm, 64, 1000);
    CHECK(sf_audio_track_write(&track, pcm, 15, 0, &written) == SF_OK && written == 15);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK);
    CHECK(status.queued == 15 && !status.playing && status.underruns == 0);
    /* The first period fades in, the second one plays at the full gain. */
    CHECK(sf_audio_track_write(&track, pcm, 1, 0, NULL) == SF_OK);
    CHECK(tick(&device) == 0 && period[PERIOD - 1] > 800 && period[PERIOD - 1] < 1000);
    CHECK(period[1] > 0 && period[2] > period[1]);
    CHECK(tick(&device) == 1000 && all(PERIOD, 1000));
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK && status.playing);

    /* A full queue holds one frame less than its storage. */
    CHECK(sf_audio_track_write(&track, pcm, 64, 0, &written) == SF_ERR_TIMEOUT && written == 31);
    CHECK(sf_audio_track_write(&track, pcm, 1, 5, &written) == SF_ERR_TIMEOUT && written == 0);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(tick(&device) == 1000 && all(PERIOD, 1000));
    }
    /* Seven frames are left. The period ends in silence and counts an underrun. */
    CHECK(tick(&device) == 1000 && period[6] == 1000 && period[7] == 0);
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK);
    CHECK(status.queued == 0 && !status.playing && status.underruns == 1);
    CHECK(sf_audio_track_write(&track, pcm, 8, 0, NULL) == SF_OK);
    CHECK(tick(&device) == 0 && all(PERIOD, 0)); /* Below the start level again. */

    /* Drain plays the rest and is no underrun. Nothing clocks the sink here, so it
     * times out first. */
    CHECK(sf_audio_track_drain(&track, 2) == SF_ERR_TIMEOUT);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    atomic_store(&track.draining, true);
    CHECK(tick(&device) == 0 && period[PERIOD - 1] > 800);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    atomic_store(&track.draining, false);
    /* The device plays the last frames one period after the queue ran empty. */
    CHECK(sf_audio_track_drain(&track, 0) == SF_ERR_TIMEOUT);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    CHECK(sf_audio_track_drain(&track, 0) == SF_OK);
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK && status.underruns == 1);

    /* Pause fades out within a period and keeps the queue. */
    CHECK(sf_audio_track_write(&track, pcm, 31, 0, NULL) == SF_OK);
    tick(&device);
    CHECK(tick(&device) == 1000);
    CHECK(sf_audio_track_pause(&track, true) == SF_OK);
    CHECK(tick(&device) == 1000 && period[PERIOD - 1] < 200);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK && status.queued == 7);
    CHECK(sf_audio_track_pause(&track, false) == SF_OK);
    CHECK(tick(&device) == 0 && period[PERIOD - 2] > 800 && period[PERIOD - 1] == 0);

    /* Flush drops the queue. */
    CHECK(sf_audio_track_write(&track, pcm, 31, 0, NULL) == SF_OK);
    CHECK(sf_audio_track_flush(&track) == SF_OK);
    CHECK(sf_audio_track_get_status(&track, &status) == SF_OK && status.queued == 0);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));

    /* -6.02 dB is half, and the output gain scales once more without a sink volume. */
    CHECK(sf_audio_track_set_gain(&track, -602) == SF_OK);
    CHECK(sf_audio_track_write(&track, pcm, 31, 0, NULL) == SF_OK);
    tick(&device);
    CHECK(tick(&device) >= 499 && period[0] <= 501);
    CHECK(sf_audio_output_set_gain(&output, -602) == SF_OK);
    tick(&device);
    CHECK(sf_audio_track_write(&track, pcm, 16, 0, NULL) == SF_OK);
    CHECK(tick(&device) >= 249 && period[0] <= 251);
    CHECK(sf_audio_track_set_gain(&track, SF_AUDIO_GAIN_MUTE) == SF_OK);
    tick(&device);
    CHECK(tick(&device) == 0);

    CHECK(sf_audio_track_close(&track) == SF_OK);
    CHECK(sf_audio_track_close(&track) == SF_ERR_INVALID_STATE);
    CHECK(tick(&device) == 0 && all(PERIOD, 0));
    CHECK(sf_audio_output_close(&output) == SF_OK && !device.render);

    /* A sink with a volume takes the output gain itself. */
    const sf_audio_sink_t loud = {&device, start_sink, stop, set_gain};
    CHECK(sf_audio_output_open(&output, &loud, &mono) == SF_OK);
    CHECK(sf_audio_output_set_gain(&output, -1250) == SF_OK && device.gain == -1250);
    CHECK(sf_audio_output_close(&output) == SF_OK);
}

static void test_mix(void)
{
    device_t device = {0};
    const sf_audio_sink_t sink = {&device, start_sink, stop, NULL};
    sf_audio_output_t output = {0};
    sf_audio_track_t music = {0}, prompt = {0};
    static int16_t music_queue[2 * 64], prompt_queue[64], pcm[2 * 64];

    CHECK(sf_audio_output_open(&output, &sink, &(sf_audio_format_t){RATE, 2}) == SF_OK);
    sf_audio_track_config_t config = {
        .format = {RATE, 2}, .buffer = music_queue, .frames = 64, .start_frames = 1};
    CHECK(sf_audio_track_open(&output, &config, &music) == SF_OK);
    config = (sf_audio_track_config_t){.format = {RATE, 1},
                                       .buffer = prompt_queue,
                                       .frames = 64,
                                       .start_frames = 1,
                                       .priority = 1};
    CHECK(sf_audio_track_open(&output, &config, &prompt) == SF_OK);

    static int16_t tune[2 * 63];
    for (unsigned i = 0; i < 63; ++i) {
        tune[2 * i] = 3000;
        tune[2 * i + 1] = -5000;
    }
    CHECK(sf_audio_track_write(&music, tune, 63, 0, NULL) == SF_OK);
    tick(&device);
    tick(&device);
    CHECK(period[0] == 3000 && period[1] == -5000 && period[14] == 3000 && period[15] == -5000);

    /* One channel plays on both sides and adds to the music. */
    fill(pcm, 64, 200);
    sf_audio_track_write(&music, tune, 63, 0, NULL); /* Keep the music going. */
    CHECK(sf_audio_track_write(&prompt, pcm, 24, 0, NULL) == SF_OK);
    tick(&device);
    tick(&device);
    CHECK(period[0] == 3200 && period[1] == -4800);
    tick(&device);
    tick(&device); /* The prompt ran empty. */
    CHECK(period[0] == 3000 && period[1] == -5000);
    CHECK(sf_audio_track_close(&prompt) == SF_OK);

    /* The sum stops at full scale. */
    fill(pcm, 64, 32000);
    sf_audio_track_write(&music, tune, 63, 0, NULL);
    config.gain = 0;
    CHECK(sf_audio_track_open(&output, &config, &prompt) == SF_OK);
    CHECK(sf_audio_track_write(&prompt, pcm, 24, 0, NULL) == SF_OK);
    tick(&device);
    tick(&device);
    CHECK(period[0] == 32767 && period[1] == 27000);
    CHECK(sf_audio_track_close(&prompt) == SF_OK);

    /* A track of a higher priority turns the music down while it plays. */
    config.duck = SF_AUDIO_GAIN_MUTE;
    CHECK(sf_audio_track_open(&output, &config, &prompt) == SF_OK);
    fill(pcm, 64, 100);
    sf_audio_track_write(&music, tune, 63, 0, NULL);
    CHECK(sf_audio_track_write(&prompt, pcm, 16, 0, NULL) == SF_OK);
    CHECK(tick(&device) == 3000); /* Both fade for one period. */
    CHECK(tick(&device) == 100 && period[1] == 100);
    tick(&device); /* The prompt is over, and the music comes back. */
    CHECK(period[0] == 0 && period[15] < -4000);
    CHECK(tick(&device) == 3000 && period[1] == -5000);
    /* Equal priorities leave each other alone. */
    CHECK(sf_audio_track_close(&prompt) == SF_OK);
    config.priority = 0;
    CHECK(sf_audio_track_open(&output, &config, &prompt) == SF_OK);
    sf_audio_track_write(&music, tune, 63, 0, NULL);
    CHECK(sf_audio_track_write(&prompt, pcm, 16, 0, NULL) == SF_OK);
    tick(&device);
    CHECK(tick(&device) == 3100);
    CHECK(sf_audio_track_close(&prompt) == SF_OK);
    CHECK(sf_audio_track_close(&music) == SF_OK);
    CHECK(sf_audio_output_close(&output) == SF_OK);

    /* Two channels are averaged for a mono output. */
    CHECK(sf_audio_output_open(&output, &sink, &(sf_audio_format_t){RATE, 1}) == SF_OK);
    config = (sf_audio_track_config_t){
        .format = {RATE, 2}, .buffer = music_queue, .frames = 64, .start_frames = 1};
    CHECK(sf_audio_track_open(&output, &config, &music) == SF_OK);
    CHECK(sf_audio_track_write(&music, tune, 63, 0, NULL) == SF_OK);
    tick(&device);
    CHECK(tick(&device) == -1000 && all(PERIOD, -1000));
    CHECK(sf_audio_track_close(&music) == SF_OK);
    CHECK(sf_audio_output_close(&output) == SF_OK);
}

static void test_input(void)
{
    device_t device = {0};
    const sf_audio_source_t source = {&device, start_source, stop};
    sf_audio_input_t input = {0};
    sf_audio_reader_t wide = {0}, narrow = {0};
    sf_audio_reader_status_t status;
    static int16_t wide_queue[2 * 32], narrow_queue[12], pcm[2 * 32];
    size_t count = 99;

    CHECK(sf_audio_input_open(&input, &source, &(sf_audio_format_t){0, 1}) == SF_ERR_INVALID_ARG);
    CHECK(sf_audio_input_open(&input, &source, &(sf_audio_format_t){RATE, 1}) == SF_OK);
    sf_audio_reader_config_t config = {.format = {RATE, 2}, .buffer = wide_queue, .frames = 32};
    CHECK(sf_audio_reader_open(&input, &config, &wide) == SF_OK);
    config = (sf_audio_reader_config_t){.format = {48000, 1}, .buffer = narrow_queue, .frames = 12};
    CHECK(sf_audio_reader_open(&input, &config, &narrow) == SF_ERR_NOT_SUPPORTED);
    config.format.rate_hz = RATE;
    CHECK(sf_audio_reader_open(&input, &config, &narrow) == SF_OK);
    CHECK(sf_audio_input_close(&input) == SF_ERR_BUSY);
    CHECK(sf_audio_reader_read(&wide, pcm, 4, 2, &count) == SF_ERR_TIMEOUT && count == 0);

    int16_t mic[PERIOD];
    for (unsigned round = 0; round < 2; ++round) {
        for (unsigned i = 0; i < PERIOD; ++i) {
            mic[i] = (int16_t)(100 * round + i);
        }
        device.capture(device.user, mic, PERIOD);
    }
    /* Every reader has its own queue. The small one lost the end of the second period. */
    CHECK(sf_audio_reader_get_status(&narrow, &status) == SF_OK);
    CHECK(status.queued == 11 && status.dropped == 5);
    CHECK(sf_audio_reader_read(&narrow, pcm, 12, 0, &count) == SF_ERR_TIMEOUT && count == 11);
    CHECK(pcm[0] == 0 && pcm[7] == 7 && pcm[8] == 100 && pcm[10] == 102);
    CHECK(sf_audio_reader_read(&wide, pcm, 16, 0, &count) == SF_OK && count == 16);
    CHECK(pcm[0] == 0 && pcm[1] == 0 && pcm[14] == 7 && pcm[15] == 7 && pcm[31] == 107);
    CHECK(sf_audio_reader_get_status(&wide, &status) == SF_OK);
    CHECK(status.queued == 0 && status.dropped == 0);
    CHECK(sf_audio_reader_close(&narrow) == SF_OK);
    CHECK(sf_audio_reader_close(&wide) == SF_OK);
    CHECK(sf_audio_reader_close(&wide) == SF_ERR_INVALID_STATE);
    CHECK(sf_audio_input_close(&input) == SF_OK && !device.capture);

    /* Two channels are averaged for a mono reader. */
    CHECK(sf_audio_input_open(&input, &source, &(sf_audio_format_t){RATE, 2}) == SF_OK);
    CHECK(sf_audio_reader_open(&input, &config, &narrow) == SF_OK);
    const int16_t stereo[] = {100, 300, -200, -400};
    device.capture(device.user, stereo, 2);
    CHECK(sf_audio_reader_read(&narrow, pcm, 2, 0, NULL) == SF_OK);
    CHECK(pcm[0] == 200 && pcm[1] == -300);
    CHECK(sf_audio_reader_close(&narrow) == SF_OK);
    CHECK(sf_audio_input_close(&input) == SF_OK);
}

int main(void)
{
    test_track();
    test_mix();
    test_input();
    return 0;
}
