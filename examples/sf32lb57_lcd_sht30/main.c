#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/runtime/api.h"
#include "components/sht30/sht30.h"
#include <stdio.h>

static sf_err_t measure_once(sht30_sample_t *sample)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }

    /* Application wiring. ADDR low selects 0x44, ADDR high selects 0x45. */
    const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
    err = sht30_measure(&sensor, sample);
    sf_err_t close = sf_i2c_close(bus);
    return err == SF_OK ? close : err;
}

int sf_app_main(void)
{
    /* The runner owns the console through the final status marker. */
    sf_uart_handle_t uart = sf32lb57_lcd_runner_console();
    sht30_sample_t sample;
    sf_err_t err = measure_once(&sample);
    if (err != SF_OK) {
        const char *message = err == SF_ERR_NACK ? "SHT30 NACK, check wiring and ADDR\n"
                                                 : "SHT30 measurement failed\n";
        sf_uart_write_string(uart, message, 50);
        return 1;
    }

    char text[80];
    long temperature = sample.temperature_mc;
    unsigned long magnitude = (unsigned long)(temperature < 0 ? -temperature : temperature);
    unsigned long rh = sample.humidity_milli_pct;
    int n = snprintf(text, sizeof(text), "T=%s%lu.%03lu C  RH=%lu.%03lu %%\r\n",
                     temperature < 0 ? "-" : "", magnitude / 1000, magnitude % 1000, rh / 1000,
                     rh % 1000);
    if (n < 0 || (size_t)n >= sizeof(text)) {
        return 1;
    }
    return sf_uart_write(uart, text, (size_t)n, 50) == SF_OK ? 0 : 1;
}
