#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/rgb.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"

int sf_app_main(void)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }

    sf32lb57_lcd_rgb_handle_t led;
    err = sf32lb57_lcd_rgb_open(bus, &led);
    if (err == SF_OK) {
        err = sf32lb57_lcd_rgb_write(led, SF32LB57_LCD_GREEN, true);
        if (err == SF_OK) {
            sf_sleep_ms(500);
        }
        sf_err_t close = sf32lb57_lcd_rgb_close(led);
        if (close != SF_OK) {
            return close;
        }
    }
    sf_err_t close = sf_i2c_close(bus);
    return err == SF_OK ? close : err;
}
