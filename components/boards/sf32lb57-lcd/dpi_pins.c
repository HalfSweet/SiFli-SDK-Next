#include "components/boards/sf32lb57-lcd/display_pins.h"
#include "components/timer/pwm.h"

/* GPTIM2 runs from the 48 MHz source. 480 ticks gives a 100 kHz backlight. */
enum { CHANNEL = 2, PERIOD = 480 };

sf_err_t sf32lb57_lcd_dpi_backlight(sf32lb57_lcd_display_pins_t *pins, unsigned percent)
{
    if (!pins || percent > 100) {
        return SF_ERR_INVALID_ARG;
    }
    if (!pins->backlight || !pins->count) {
        return SF_ERR_INVALID_STATE;
    }
    return sf_pwm_set(pins->backlight, CHANNEL, (PERIOD * percent + 50) / 100);
}

sf_err_t sf32lb57_lcd_dpi_pins_open(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus)
{
    /* FPC1 RGB888. DVP and some expansion signals share these pads. The
     * WS2812B shares PA11 on v1.0. Leave those clients idle throughout. */
    static const sf32lb57_lcd_display_route_t dpi[] = {
        {SF_PA11, SF_GPTIM2_CH2, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA24, SF_LCDC_DPI_R0, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA25, SF_LCDC_DPI_R1, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA26, SF_LCDC_DPI_R2, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA27, SF_LCDC_DPI_R3, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA28, SF_LCDC_DPI_R4, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA29, SF_LCDC_DPI_R5, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA30, SF_LCDC_DPI_R6, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA31, SF_LCDC_DPI_R7, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA32, SF_LCDC_DPI_G0, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA33, SF_LCDC_DPI_G1, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA37, SF_LCDC_DPI_G2, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA38, SF_LCDC_DPI_G3, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA39, SF_LCDC_DPI_G4, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA40, SF_LCDC_DPI_G5, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA41, SF_LCDC_DPI_G6, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA42, SF_LCDC_DPI_G7, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA43, SF_LCDC_DPI_B0, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA44, SF_LCDC_DPI_B1, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA45, SF_LCDC_DPI_B2, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA52, SF_LCDC_DPI_B3, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA53, SF_LCDC_DPI_B4, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA54, SF_LCDC_DPI_B5, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA46, SF_LCDC_DPI_B6, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA47, SF_LCDC_DPI_B7, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA49, SF_LCDC_DPI_HSYNC, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA51, SF_LCDC_DPI_VSYNC, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA50, SF_LCDC_DPI_DE, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA48, SF_LCDC_DPI_CLK, SF_INPUT_DISABLE, SF_DRIVE_1},
    };
    enum { COUNT = sizeof(dpi) / sizeof(dpi[0]) };
    static sf_pin_state_t saved[COUNT];
    if (!pins || !bus) {
        return SF_ERR_INVALID_ARG;
    }
    if (pins->reset.mask || pins->backlight) {
        return SF_ERR_INVALID_STATE;
    }

    /* Reserve GPTIM2 before touching the expander. Start dark before routing PA11. */
    const sf_timer_config_t cfg = {.tick_hz = 48000000, .period_ticks = PERIOD};
    sf_err_t err = sf_timer_open(&sf_gptim2, &cfg, &pins->backlight);
    if (err != SF_OK) {
        return err;
    }
    pins->close_timer = sf_timer_close;
    err = sf_pwm_set(pins->backlight, CHANNEL, 0);
    if (err == SF_OK) {
        err = sf_timer_start(pins->backlight);
    }
    if (err != SF_OK) {
        sf_err_t rollback = sf32lb57_lcd_display_pins_close(pins);
        return rollback == SF_OK ? err : rollback;
    }
    return sf32lb57_lcd_display_route(pins, bus, dpi, saved, COUNT);
}
