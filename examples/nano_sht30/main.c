#include "components/boards/nano/i2c.h"
#include "components/runtime/api.h"
#include "components/sht30/sht30.h"

/* Read sample in a debugger when sf_exit_status is SF_OK. */
volatile sht30_sample_t sample;

int sf_app_main(void)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf_nano_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    /* ADDR low selects 0x44. Use 0x45 with ADDR high. */
    const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
    sht30_sample_t measurement;
    err = sht30_measure(&sensor, &measurement);
    if (err == SF_OK) {
        sample = measurement;
    }
    sf_err_t closed = sf_i2c_close(bus);
    return err == SF_OK ? closed : err;
}
