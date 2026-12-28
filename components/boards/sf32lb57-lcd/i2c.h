#ifndef SF32LB57_LCD_I2C_H
#define SF32LB57_LCD_I2C_H

#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Route I2C1 to PA22/PA23 and open once in the owning task. The onboard AW9523 uses 0x59.
 * Keep the bus open until all clients finish, then call sf_i2c_close(). */
sf_err_t sf32lb57_lcd_i2c_open(sf_i2c_bus_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
