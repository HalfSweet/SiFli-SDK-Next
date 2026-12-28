#include "components/clock/clock.h"
#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/qspi.h"
#include "components/lvgl_display/display.h"
#include "components/lvgl_demo/demo.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "lvgl.h"

/* Draw into one 20-row strip while LCDC reads the other. */
static _Alignas(4) uint16_t strip[2][SF_SFLCM1P85_WIDTH * 20];

static sf_err_t show(sf_co5300_handle_t panel)
{
    sf_lvgl_display_t ui = {0};
    sf_display_t display = sf_co5300_display(panel);
    const sf_lvgl_config_t config = {
        .buffer = strip[0],
        .buffer2 = strip[1],
        .buffer_size = sizeof(strip[0]),
    };
    sf_err_t err = sf_lvgl_display_open(&display, &config, &ui);
    if (err != SF_OK) {
        return err;
    }
    sf_lvgl_demo_t view = sf_lvgl_demo_create(ui.display, "QSPI");
    const unsigned levels[] = {35, 72, 50};
    for (unsigned i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        sf_lvgl_demo_level(&view, levels[i]);
        lv_refr_now(ui.display);
        err = sf_lvgl_display_wait(&ui);
        if (err == SF_OK) {
            err = sf_co5300_set_brightness(panel, levels[i]);
        }
        if (err != SF_OK) {
            break;
        }
        sf_sleep_ms(1200);
    }
    sf_lvgl_display_close(&ui);
    return err;
}

int sf_app_main(void)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf_clock_set_hclk(240000000);
    if (err != SF_OK) {
        return err;
    }
    err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    sf_co5300_handle_t panel;
    err = sf32lb57_lcd_qspi_open(bus, &panel);
    if (err == SF_OK) {
        lv_init();
        err = show(panel);
        lv_deinit();
        sf_err_t close = sf32lb57_lcd_qspi_close(panel);
        if (close != SF_OK) {
            return close;
        }
    }
    sf_err_t close = sf_i2c_close(bus);
    return err == SF_OK ? close : err;
}
