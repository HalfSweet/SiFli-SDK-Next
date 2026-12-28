#include "components/boards/mosaico/i2c.h"
#include "components/pinmux/pinmux.h"

sf_err_t sf_mosaico_i2c_open(sf_i2c_bus_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    static const sf_pin_config_t scl = {
        .signal = SF_I2C2_SCL, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    static const sf_pin_config_t sda = {
        .signal = SF_I2C2_SDA, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    sf_err_t err = sf_pin_configure(SF_PA24, &scl);
    if (err == SF_OK) {
        err = sf_pin_configure(SF_PA25, &sda);
    }
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    return err == SF_OK ? sf_i2c_open(&sf_i2c2, &config, out) : err;
}
