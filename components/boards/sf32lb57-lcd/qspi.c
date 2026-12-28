#include "components/boards/sf32lb57-lcd/qspi.h"
#include "components/boards/sf32lb57-lcd/display_pins.h"
#include "components/runtime/time.h"

static sf32lb57_lcd_display_pins_t pins;
static sf_lcdc_handle_t lcd;
static sf_co5300_handle_t active;
static bool sleeping;

static sf_err_t release(void)
{
    if (lcd) {
        sf_err_t err = sf_lcdc_close(lcd);
        if (err != SF_OK) {
            return err;
        }
        lcd = NULL;
    }
    return sf32lb57_lcd_display_pins_close(&pins);
}

sf_err_t sf32lb57_lcd_qspi_open(sf_i2c_bus_handle_t bus, sf_co5300_handle_t *out)
{
    if (!bus || !out) {
        return SF_ERR_INVALID_ARG;
    }
    if (active) {
        return SF_ERR_BUSY;
    }
    /* Finish a previously interrupted rollback before claiming anything. */
    sf_err_t err = release();
    if (err != SF_OK) {
        return err;
    }
    const sf_lcdc_config_t config = {.clock_hz = 48000000, .read_hz = 2000000};
    err = sf_lcdc_open(&sf_lcdc1, &config, &lcd);
    if (err != SF_OK) {
        return err;
    }
    err = sf32lb57_lcd_display_pins_open(&pins, bus);
    /* Establish a complete high-low-high reset pulse even after a warm boot. */
    if (err == SF_OK) {
        err = sf32lb57_lcd_display_reset(&pins, false);
    }
    if (err == SF_OK) {
        sf_sleep_ms(11);
        err = sf32lb57_lcd_display_reset(&pins, true);
    }
    if (err == SF_OK) {
        sf_sleep_ms(11);
        err = sf32lb57_lcd_display_reset(&pins, false);
    }
    if (err == SF_OK) {
        sf_sleep_ms(51);
        err = sf_co5300_open(lcd, &sf_co5300_sflcm1p85, &active);
    }
    if (err != SF_OK) {
        sf_err_t cleanup = release();
        return cleanup == SF_OK ? err : cleanup;
    }
    sleeping = false;
    *out = active;
    return SF_OK;
}

sf_err_t sf32lb57_lcd_qspi_close(sf_co5300_handle_t panel)
{
    if (!panel || panel != active) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sleeping) {
        sf_err_t err = sf_co5300_close(panel);
        if (err != SF_OK) {
            return err;
        }
        sleeping = true;
    }
    sf_err_t err = release();
    if (err == SF_OK) {
        active = NULL;
    }
    return err;
}
