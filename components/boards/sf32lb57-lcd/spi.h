#ifndef SF32LB57_LCD_SPI_H
#define SF32LB57_LCD_SPI_H

#include "components/pinmux/pinmux.h"
#include "components/spi/cs.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Optional external SPI1 wiring. Check expansion wiring and camera use first.
 * The owner zero-initializes these objects and keeps them at stable addresses.
 * Open active-low chip selects before connecting SCLK. Stop transfers and close
 * the bus before closing the bus pins and then the chip selects. */
typedef struct {
    sf_pin_state_t saved[3];
    uint8_t count;
} sf32lb57_lcd_spi_pins_t;

typedef struct {
    sf_pin_state_t saved;
    uint8_t line;
    bool saved_high;
} sf32lb57_lcd_spi_cs_t;

/* SPI1 clock on PA28, MOSI on PA24 and MISO on PA25. */
sf_err_t sf32lb57_lcd_spi_pins_open(sf32lb57_lcd_spi_pins_t *pins);
sf_err_t sf32lb57_lcd_spi_pins_close(sf32lb57_lcd_spi_pins_t *pins);

/* Use one state per CS on SF_PA29 or SF_PA30. Pass &device.cs as out. */
sf_err_t sf32lb57_lcd_spi_cs_open(sf32lb57_lcd_spi_cs_t *state, sf_pad_t pad, sf_spi_cs_t *out);
sf_err_t sf32lb57_lcd_spi_cs_close(sf32lb57_lcd_spi_cs_t *state);

#ifdef __cplusplus
}
#endif
#endif
