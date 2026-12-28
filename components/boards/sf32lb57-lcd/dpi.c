#include "components/boards/sf32lb57-lcd/dpi.h"
#include "components/boards/sf32lb57-lcd/display_pins.h"
#include "components/runtime/time.h"

static sf32lb57_lcd_display_pins_t pins;
static sf_lcdc_dpi_handle_t active;
static bool stopped;

sf_err_t sf32lb57_lcd_dpi_open(sf_i2c_bus_handle_t bus, uint16_t *pixels, uint16_t *pixels2,
                               size_t bytes, sf_lcdc_dpi_handle_t *out)
{
    if (!bus || !out || !pixels || bytes < SF_HTM_H070A20_BYTES) {
        return SF_ERR_INVALID_ARG;
    }
    if (active) {
        return SF_ERR_BUSY;
    }
    sf_err_t err = sf32lb57_lcd_display_pins_close(&pins);
    if (err != SF_OK) {
        return err;
    }
    err = sf32lb57_lcd_dpi_pins_open(&pins, bus);
    if (err == SF_OK) {
        sf_sleep_ms(11);
        err = sf32lb57_lcd_display_reset(&pins, false);
    }
    if (err == SF_OK) {
        sf_sleep_ms(501);
        err = sf_htm_h070a20_open(&sf_lcdc1, pixels, pixels2, bytes, &active);
    }
    if (err != SF_OK) {
        sf_err_t cleanup = sf32lb57_lcd_display_pins_close(&pins);
        return cleanup == SF_OK ? err : cleanup;
    }
    stopped = false;
    *out = active;
    return SF_OK;
}

sf_err_t sf32lb57_lcd_dpi_set_brightness(sf_lcdc_dpi_handle_t panel, unsigned percent)
{
    if (!panel || panel != active || stopped) {
        return SF_ERR_INVALID_STATE;
    }
    return sf32lb57_lcd_dpi_backlight(&pins, percent);
}

sf_err_t sf32lb57_lcd_dpi_close(sf_lcdc_dpi_handle_t panel)
{
    if (!panel || panel != active) {
        return SF_ERR_INVALID_STATE;
    }
    if (!stopped) {
        sf_err_t err = sf32lb57_lcd_dpi_backlight(&pins, 0);
        if (err != SF_OK) {
            return err;
        }
        err = sf_lcdc_dpi_close(panel);
        if (err != SF_OK) {
            return err;
        }
        stopped = true;
    }
    sf_err_t err = sf32lb57_lcd_display_pins_close(&pins);
    if (err == SF_OK) {
        active = NULL;
    }
    return err;
}
