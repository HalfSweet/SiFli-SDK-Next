#include "components/boards/mosaico/expander.h"
#include "components/runtime/mutex.h"
#include "components/tca9555/tca9555.h"

enum {
    SENSORS_ON = 1u << 7,
    OUTPUTS = SF_MOSAICO_ANTENNA | SF_MOSAICO_WIFI_KEY | SF_MOSAICO_WIFI_WAKE |
        SF_MOSAICO_SPEAKER_ON | SF_MOSAICO_MICROPHONE_ON | SF_MOSAICO_WIFI_ON | SF_MOSAICO_5V_ON |
        SF_MOSAICO_PANEL_VCI | SF_MOSAICO_TOUCH_RUN | SF_MOSAICO_MOTOR_ON | SF_MOSAICO_PANEL_RUN |
        SF_MOSAICO_PANEL_ON,
};

static sf_mutex_t lock;
static sf_i2c_device_t chip;

sf_err_t sf_mosaico_expander_open(sf_i2c_bus_handle_t bus)
{
    if (!bus) {
        return SF_ERR_INVALID_ARG;
    }
    if (chip.bus) {
        return chip.bus == bus ? SF_OK : SF_ERR_BUSY;
    }
    /* One call, so that the sensor supply never drops while the rest switches off. */
    const sf_i2c_device_t device = {.bus = bus, .address = 0x20};
    sf_err_t err = sf_tca9555_drive(&device, OUTPUTS | SENSORS_ON, SENSORS_ON);
    if (err == SF_OK && !sf_mutex_init(&lock)) {
        err = SF_ERR_NO_MEM;
    }
    if (err == SF_OK) {
        chip = device;
    }
    return err;
}

sf_err_t sf_mosaico_expander_set(uint16_t outputs, bool high)
{
    if (!outputs || (outputs & ~OUTPUTS)) {
        return SF_ERR_INVALID_ARG;
    }
    if (!chip.bus) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sf_mutex_take(&lock, 50)) {
        return SF_ERR_TIMEOUT;
    }
    sf_err_t err = sf_tca9555_drive(&chip, outputs, high ? outputs : 0);
    sf_mutex_give(&lock);
    return err;
}
