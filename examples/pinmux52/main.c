/* SF32LB52JUD6. Route I2C1 before the application starts its controller. */
#include "components/cmsis/cm33.h"
#include "components/pinmux/pinmux.h"

/* A debugger can change this at sf_entry, just as an application can read
 * its wiring from a hardware revision strap or a stored preference. */
volatile sf_pad_t data_pad = SF_PA42;
volatile sf_err_t route_status = SF_ERR_INVALID_STATE;

static sf_err_t route_i2c(sf_pad_t sda)
{
    if (sda == SF_PA41) {
        return SF_ERR_INVALID_ARG;
    }
    static const sf_pin_config_t data = {
        .signal = SF_I2C1_SDA, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    static const sf_pin_config_t clock = {
        .signal = SF_I2C1_SCL, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    sf_err_t err = sf_pin_configure(sda, &data);
    return err == SF_OK ? sf_pin_configure(SF_PA41, &clock) : err;
}

_Noreturn void sf_entry(void)
{
    route_status = route_i2c(data_pad);
    for (;;) {
        __WFI();
    }
}
