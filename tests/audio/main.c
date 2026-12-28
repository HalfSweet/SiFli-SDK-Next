#include "components/cmsis/cm33.h"
#include "components/i2s/i2s.h"
#include "components/pdm/pdm.h"
#include "components/runtime/api.h"

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (0)

/* Observed by the MMIO model, never passed to the drivers. */
enum { NORMAL, STALL, FAULT, DRAIN_STALL };
volatile uint32_t audio_injection;

static int capture(void)
{
    sf_pdm_handle_t mic = NULL;
    sf_pdm_config_t config = {.sample_rate_hz = 44100};
    int16_t samples[4];
    CHECK(sf_pdm_open(&sf_pdm1, &config, &mic) == SF_ERR_NOT_SUPPORTED);
    config.sample_rate_hz = 8000;
    const uint32_t rates[] = {8000, 16000, 32000, 48000};
    for (unsigned i = 0; i < 4; ++i) {
        config.sample_rate_hz = rates[i];
        config.channels = i == 1 ? SF_PDM_RIGHT : i == 2 ? SF_PDM_STEREO : SF_PDM_LEFT;
        CHECK(sf_pdm_open(&sf_pdm1, &config, &mic) == SF_OK);
        CHECK(sf_pdm_open(&sf_pdm1, &config, &mic) == SF_ERR_BUSY);
        CHECK(sf_pdm_set_gain(mic, 128, 1) == SF_ERR_INVALID_ARG);
        CHECK(sf_pdm_set_gain(mic, 21, 33) == SF_OK);
        CHECK(sf_pdm_read(mic, samples, 3) == SF_ERR_INVALID_ARG);
        CHECK(sf_pdm_read(mic, NULL, 4) == SF_ERR_INVALID_ARG);
        CHECK(sf_pdm_read(mic, samples, 4) == SF_OK);
        CHECK(samples[0] == (i == 1 ? 22 : 11) && samples[1] == -1);
        CHECK(samples[2] == -32768 && samples[3] == 32767);
        if (i == 1) {
            audio_injection = FAULT;
            CHECK(sf_pdm_read(mic, samples, 4) == SF_ERR_IO);
            audio_injection = STALL;
            CHECK(sf_pdm_read(mic, samples, 4) == SF_ERR_TIMEOUT);
            audio_injection = NORMAL;
            CHECK(sf_pdm_read(mic, samples, 4) == SF_OK);
        }
#ifdef SF32LB57X
        if (i == 2) {
            sf_pdm_handle_t second;
            CHECK(sf_pdm_open(&sf_pdm2, &config, &second) == SF_OK);
            CHECK(sf_pdm_read(second, samples, 4) == SF_OK);
            CHECK(sf_pdm_close(second) == SF_OK);
            CHECK(sf_pdm_read(mic, samples, 4) == SF_OK);
        }
#endif
        CHECK(sf_pdm_close(mic) == SF_OK);
        CHECK(sf_pdm_read(mic, samples, 4) == SF_ERR_INVALID_STATE);
        CHECK(sf_pdm_close(mic) == SF_ERR_INVALID_STATE);
    }
    return 0;
}

static int serial(void)
{
    sf_i2s_config_t config = {.sample_rate_hz = 16000, .slot_bits = 32};
    sf_i2s_handle_t stream = NULL;
    sf_i2s_frame_t frames[2];
#ifdef SF32LB57X
    const sf_i2s_controller_t *controller = &sf_i2s2;
#else
    const sf_i2s_controller_t *controller = &sf_i2s1;
#endif
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_ERR_NOT_SUPPORTED);
    config.slot_bits = 0;
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_OK);
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_ERR_BUSY);
    CHECK(sf_i2s_read(stream, frames, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2s_write(stream, NULL, 2) == SF_ERR_INVALID_ARG);
    CHECK(sf_i2s_read(stream, frames, 2) == SF_OK);
    CHECK(frames[0].left == 11 && frames[0].right == -1);
    CHECK(frames[1].left == -32768 && frames[1].right == 32767);
#ifdef SF32LB57X
    sf_i2s_handle_t receiver;
    CHECK(sf_i2s_open(&sf_i2s1, &config, &receiver) == SF_OK);
    CHECK(sf_i2s_read(receiver, frames, 2) == SF_OK);
    CHECK(sf_i2s_write(receiver, frames, 2) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_i2s_close(receiver) == SF_OK);
#endif
    CHECK(sf_i2s_write(stream, frames, 2) == SF_OK);
    audio_injection = FAULT;
    CHECK(sf_i2s_read(stream, frames, 2) == SF_ERR_IO);
    CHECK(sf_i2s_write(stream, frames, 2) == SF_ERR_IO);
    audio_injection = STALL;
    CHECK(sf_i2s_read(stream, frames, 2) == SF_ERR_TIMEOUT);
    CHECK(sf_i2s_write(stream, frames, 2) == SF_ERR_TIMEOUT);
    audio_injection = DRAIN_STALL;
    CHECK(sf_i2s_write(stream, frames, 2) == SF_ERR_TIMEOUT);
    audio_injection = NORMAL;
    CHECK(sf_i2s_read(stream, frames, 2) == SF_OK);
    CHECK(sf_i2s_write(stream, frames, 2) == SF_OK);
    CHECK(sf_i2s_close(stream) == SF_OK);
    CHECK(sf_i2s_read(stream, frames, 2) == SF_ERR_INVALID_STATE);
    CHECK(sf_i2s_close(stream) == SF_ERR_INVALID_STATE);

    config.sample_rate_hz = 44100;
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_ERR_NOT_SUPPORTED);
    config.clock = SF_I2S_CLOCK_AUDIO_PLL;
    config.slave = true;
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_OK);
    CHECK(sf_i2s_write(stream, frames, 2) == SF_OK);
    CHECK(sf_i2s_close(stream) == SF_OK);
    config.sample_rate_hz = 48000;
    config.slave = false;
    CHECK(sf_i2s_open(controller, &config, &stream) == SF_OK);
    CHECK(sf_i2s_read(stream, frames, 2) == SF_OK);
    CHECK(sf_i2s_close(stream) == SF_OK);
    return 0;
}

int sf_app_main(void)
{
    int status = capture();
    return status ? status : serial();
}
