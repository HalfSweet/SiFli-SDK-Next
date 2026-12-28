#ifndef SF32LB57_LCD_DISPLAY_PINS_H
#define SF32LB57_LCD_DISPLAY_PINS_H

#include "components/boards/sf32lb57-lcd/expander.h"
#include "components/pinmux/pinmux.h"
#include "components/timer/timer.h"

/* Private SF32LB57-LCD wiring. The owner zeroes this state and keeps it at a stable
 * address. Open asserts active-low RESET. Keep the I2C bus open through a
 * successful close, including a retry if rollback failed in open. */
typedef struct {
    sf32lb57_lcd_expander_t reset;
    sf_pin_state_t *saved;
    size_t count;
    sf_timer_handle_t backlight;
    sf_err_t (*close_timer)(sf_timer_handle_t timer);
} sf32lb57_lcd_display_pins_t;

sf_err_t sf32lb57_lcd_display_pins_open(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus);
sf_err_t sf32lb57_lcd_display_reset(sf32lb57_lcd_display_pins_t *pins, bool asserted);
sf_err_t sf32lb57_lcd_display_pins_close(sf32lb57_lcd_display_pins_t *pins);

/* DPI adds an active-high GPTIM2_CH2 backlight, initially off. */
sf_err_t sf32lb57_lcd_dpi_pins_open(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus);
sf_err_t sf32lb57_lcd_dpi_backlight(sf32lb57_lcd_display_pins_t *pins, unsigned percent);

typedef struct {
    sf_pad_t pad;
    sf_signal_t signal;
    sf_pin_input_t input;
    sf_pin_drive_t drive;
} sf32lb57_lcd_display_route_t;

sf_err_t sf32lb57_lcd_display_route(sf32lb57_lcd_display_pins_t *pins, sf_i2c_bus_handle_t bus,
                                    const sf32lb57_lcd_display_route_t *routes,
                                    sf_pin_state_t *saved, size_t count);

#endif
