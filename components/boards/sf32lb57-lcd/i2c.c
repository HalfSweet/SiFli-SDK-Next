#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/pinmux/pinmux.h"

sf_err_t sf32lb57_lcd_i2c_open(sf_i2c_bus_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    static const sf_pin_config_t scl = {
        .signal = SF_I2C1_SCL, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    static const sf_pin_config_t sda = {
        .signal = SF_I2C1_SDA, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    sf_err_t err = sf_pin_configure(SF_PA22, &scl);
    if (err != SF_OK) {
        return err;
    }
    err = sf_pin_configure(SF_PA23, &sda);
    if (err != SF_OK) {
        return err;
    }
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    return sf_i2c_open(&sf_i2c1, &config, out);
}
