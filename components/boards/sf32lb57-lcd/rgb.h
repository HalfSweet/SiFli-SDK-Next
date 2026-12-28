#ifndef SF32LB57_LCD_RGB_H
#define SF32LB57_LCD_RGB_H

#include "components/i2c_master/i2c_master.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf32lb57_lcd_rgb *sf32lb57_lcd_rgb_handle_t;
typedef enum {
    SF32LB57_LCD_RED,
    SF32LB57_LCD_GREEN,
    SF32LB57_LCD_BLUE,
    SF32LB57_LCD_COLORS
} sf32lb57_lcd_color_t;

/* Serialize RGB and display open and close. Keep their shared bus open until both
 * close. RGB owns P1.1 through P1.3. The first write to a color
 * configures just that output. Reads and writes are serialized. Quiesce users
 * before close, including after partial pin setup. A failed close retains the
 * handle for a retry. */
sf_err_t sf32lb57_lcd_rgb_open(sf_i2c_bus_handle_t bus, sf32lb57_lcd_rgb_handle_t *out);
sf_err_t sf32lb57_lcd_rgb_write(sf32lb57_lcd_rgb_handle_t rgb, sf32lb57_lcd_color_t color, bool on);
/* After a write, compare the output latch with the pin before returning its logical state. */
sf_err_t sf32lb57_lcd_rgb_read(sf32lb57_lcd_rgb_handle_t rgb, sf32lb57_lcd_color_t color, bool *on);
sf_err_t sf32lb57_lcd_rgb_close(sf32lb57_lcd_rgb_handle_t rgb);

#ifdef __cplusplus
}
#endif
#endif
