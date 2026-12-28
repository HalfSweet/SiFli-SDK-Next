#ifndef SF32LB57_LCD_EXPANDER_H
#define SF32LB57_LCD_EXPANDER_H

#include "components/aw9523/aw9523.h"

/* Private single-port client. Zero-initialize storage and serialize all opens and
 * closes on the board. Each client saves and restores just its own outputs.
 * Quiesce a client before closing it. Other clients can continue to use I/O. */
typedef struct {
    sf_aw9523_t chip;
    uint8_t mask;
    bool fault;
} sf32lb57_lcd_expander_t;

sf_err_t sf32lb57_lcd_expander_open(sf32lb57_lcd_expander_t *client, sf_i2c_bus_handle_t bus,
                                    sf_aw9523_port_t port, uint8_t mask);
sf_err_t sf32lb57_lcd_expander_write(sf32lb57_lcd_expander_t *client, uint8_t bit, bool high);
sf_err_t sf32lb57_lcd_expander_read(sf32lb57_lcd_expander_t *client, uint8_t bit, bool *high);
sf_err_t sf32lb57_lcd_expander_close(sf32lb57_lcd_expander_t *client);

#endif
