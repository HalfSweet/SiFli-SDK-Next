#include "components/clock/clock.h"
#include "components/boards/sf32lb57-lcd/dpi.h"
#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/lvgl_display/display.h"
#include "components/lvgl_demo/demo.h"
#include "components/memory/memory.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include "lvgl.h"
#include <string.h>

static sf_err_t show(sf_lcdc_dpi_handle_t panel)
{
    sf_lvgl_display_t ui = {0};
    sf_display_t display = sf_lcdc_dpi_display(panel);
    sf_err_t err = sf_lvgl_display_open(&display, NULL, &ui);
    if (err != SF_OK) {
        return err;
    }
    sf_lvgl_demo_t view = sf_lvgl_demo_create(ui.display, "DPI");
    const unsigned levels[] = {35, 72, 50};
    for (unsigned i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        sf_lvgl_demo_level(&view, levels[i]);
        lv_refr_now(ui.display);
        err = sf_lvgl_display_wait(&ui);
        if (err == SF_OK) {
            err = sf32lb57_lcd_dpi_set_brightness(panel, levels[i]);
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
    sf_err_t err = sf_clock_set_hclk(240000000);
    if (err != SF_OK) {
        return err;
    }
    uint16_t *pixels = sf_malloc_dma(2 * SF_HTM_H070A20_BYTES, SF_MEM_EXTERNAL, SF_MEM_MASTER_LCDC);
    if (!pixels) {
        return SF_ERR_NO_MEM;
    }
    uint16_t *back = pixels + SF_HTM_H070A20_BYTES / sizeof(*pixels);
    memset(pixels, 0, 2 * SF_HTM_H070A20_BYTES);
    sf_i2c_bus_handle_t bus;
    err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        sf_free(pixels);
        return err;
    }
    sf_lcdc_dpi_handle_t panel;
    err = sf32lb57_lcd_dpi_open(bus, pixels, back, SF_HTM_H070A20_BYTES, &panel);
    if (err == SF_OK) {
        lv_init();
        err = show(panel);
        lv_deinit();
        sf_err_t close = sf32lb57_lcd_dpi_close(panel);
        if (close != SF_OK) {
            return close; /* Keep both frames alive until the controller stops. */
        }
    }
    sf_free(pixels);
    sf_err_t close = sf_i2c_close(bus);
    return err == SF_OK ? close : err;
}
