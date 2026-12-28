#include "components/boards/sf32lb57-lcd/display_pins.h"

enum { RESET = 1u << 7 };

sf_err_t sf32lb57_lcd_display_reset(sf32lb57_lcd_display_pins_t *pins, bool asserted)
{
    if (!pins) {
        return SF_ERR_INVALID_ARG;
    }
    return sf32lb57_lcd_expander_write(&pins->reset, RESET, !asserted);
}

sf_err_t sf32lb57_lcd_display_pins_close(sf32lb57_lcd_display_pins_t *pins)
{
    if (!pins) {
        return SF_ERR_INVALID_ARG;
    }
    /* Keep PWM and timer interrupt vectors out of QSPI-only applications. */
    if (pins->backlight) {
        sf_err_t err = pins->close_timer(pins->backlight);
        if (err != SF_OK) {
            return err;
        }
        pins->backlight = NULL;
        pins->close_timer = NULL;
    }
    while (pins->count) {
        const sf_pin_state_t *saved = &pins->saved[pins->count - 1];
        sf_err_t err = sf_pin_restore(saved->pad, saved);
        if (err != SF_OK) {
            return err;
        }
        --pins->count;
    }
    pins->saved = NULL;
    return pins->reset.mask ? sf32lb57_lcd_expander_close(&pins->reset) : SF_OK;
}

sf_err_t sf32lb57_lcd_display_route(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus,
                                    const sf32lb57_lcd_display_route_t *routes,
                                    sf_pin_state_t *saved, size_t count)
{
    sf_err_t err = sf32lb57_lcd_expander_open(&pins->reset, bus, SF_AW9523_PORT1, RESET);
    if (err == SF_OK) {
        /* Only the owner of P1.7 may use the static pad snapshots. */
        pins->saved = saved;
        err = sf32lb57_lcd_display_reset(pins, true);
    }
    for (size_t i = 0; err == SF_OK && i < count; ++i) {
        const sf32lb57_lcd_display_route_t *route = &routes[i];
        err = sf_pin_save(route->pad, &saved[i]);
        if (err == SF_OK) {
            const sf_pin_config_t cfg = {
                .signal = route->signal,
                .pull = SF_PULL_NONE,
                .input = route->input,
                .drive = route->drive,
            };
            ++pins->count;
            err = sf_pin_configure(route->pad, &cfg);
        }
    }
    if (err != SF_OK) {
        sf_err_t rollback = sf32lb57_lcd_display_pins_close(pins);
        return rollback == SF_OK ? err : rollback;
    }
    return SF_OK;
}

sf_err_t sf32lb57_lcd_display_pins_open(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus)
{
    /* SFLCM1p85 ribbon. DS0=1 and DS1=0 is 8 mA (raw drive code 1).
     * The CLK pad uses 12 mA. Connect it last and disconnect it first. */
    static const sf32lb57_lcd_display_route_t qspi[] = {
        {SF_PA29, SF_LCDC_SPI_CS, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
        {SF_PA39, SF_LCDC_SPI_DIO0, SF_INPUT_ENABLE, SF_DRIVE_1},
        {SF_PA38, SF_LCDC_SPI_DIO1, SF_INPUT_ENABLE, SF_DRIVE_1},
        {SF_PA37, SF_LCDC_SPI_DIO2, SF_INPUT_ENABLE, SF_DRIVE_1},
        {SF_PA30, SF_LCDC_SPI_DIO3, SF_INPUT_ENABLE, SF_DRIVE_1},
        {SF_PA31, SF_LCDC_SPI_CLK, SF_INPUT_DISABLE, SF_DRIVE_3},
    };
    enum { COUNT = sizeof(qspi) / sizeof(qspi[0]) };
    static sf_pin_state_t saved[COUNT];
    if (!pins || !bus) {
        return SF_ERR_INVALID_ARG;
    }
    if (pins->reset.mask || pins->backlight) {
        return SF_ERR_INVALID_STATE;
    }
    return sf32lb57_lcd_display_route(pins, bus, qspi, saved, COUNT);
}
