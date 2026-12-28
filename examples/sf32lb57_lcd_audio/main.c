#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/pdm.h"
#include "components/log/log.h"
#include "components/runtime/api.h"

enum { SAMPLE_COUNT = 1600 };
static int16_t samples[SAMPLE_COUNT];

int sf_app_main(void)
{
    /* Use the digital microphone option. PA55/56 are shared with the
     * analog microphone input and bias supply. */
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    const sf_pdm_config_t config = {.sample_rate_hz = 16000, .channels = SF_PDM_LEFT};
    sf_pdm_handle_t mic = NULL;
    err = sf32lb57_lcd_pdm_open(bus, &config, &mic);
    if (err == SF_OK) {
        err = sf_pdm_read(mic, samples, SAMPLE_COUNT);
    }
    if (mic) {
        /* Retry a transient expander failure before releasing I2C1. */
        sf_err_t closed = sf32lb57_lcd_pdm_close(mic);
        if (closed != SF_OK) {
            closed = sf32lb57_lcd_pdm_close(mic);
            if (closed != SF_OK) {
                return closed;
            }
        }
    }
    sf_err_t closed = sf_i2c_close(bus);
    if (err != SF_OK) {
        return err;
    }

    /* Exclude the initial 25 ms of microphone and filter settling. */
    int peak = 0;
    for (size_t i = SAMPLE_COUNT / 4; i < SAMPLE_COUNT; ++i) {
        int value = samples[i] < 0 ? -samples[i] : samples[i];
        if (value > peak) {
            peak = value;
        }
    }
    SF_LOGI("pdm", "16 kHz mono PCM, peak %d", peak);
    return closed;
}
