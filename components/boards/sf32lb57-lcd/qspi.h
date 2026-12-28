#ifndef SF32LB57_LCD_QSPI_H
#define SF32LB57_LCD_QSPI_H

#include "components/co5300/co5300.h"
#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One owner opens the board's QSPI ribbon and borrows I2C1 for reset.
 * Use the CO5300 APIs for drawing and brightness. Release via this BSP.
 * If close fails, keep I2C open and retry with the same panel handle. */
sf_err_t sf32lb57_lcd_qspi_open(sf_i2c_bus_handle_t bus, sf_co5300_handle_t *out);
sf_err_t sf32lb57_lcd_qspi_close(sf_co5300_handle_t panel);

#ifdef __cplusplus
}
#endif
#endif
