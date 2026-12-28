#ifndef SF32LB57_LCD_DPI_H
#define SF32LB57_LCD_DPI_H

#include "components/htm_h070a20/htm_h070a20.h"
#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HTM-H070A20 A01. Borrow I2C1 and one or two packed RGB565 frames until
 * close succeeds. bytes is the size of each frame. Pass NULL for pixels2
 * to use one live frame. Scanout starts on pixels with the backlight off. */
sf_err_t sf32lb57_lcd_dpi_open(sf_i2c_bus_handle_t bus, uint16_t *pixels, uint16_t *pixels2,
                               size_t bytes, sf_lcdc_dpi_handle_t *out);
sf_err_t sf32lb57_lcd_dpi_set_brightness(sf_lcdc_dpi_handle_t panel, unsigned percent);
sf_err_t sf32lb57_lcd_dpi_close(sf_lcdc_dpi_handle_t panel);

#ifdef __cplusplus
}
#endif
#endif
