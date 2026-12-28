#ifndef SF32LB57_LCD_PDM_H
#define SF32LB57_LCD_PDM_H

#include "components/i2c_master/i2c_master.h"
#include "components/pdm/pdm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Digital microphone option only. Serialize board opens and closes in task
 * context. Borrow I2C1 for power and reserve PA55/56 through successful close.
 * Initialize *out to NULL. If open fails and leaves a handle, rollback also
 * failed. Use that handle only to retry sf32lb57_lcd_pdm_close(). */
sf_err_t sf32lb57_lcd_pdm_open(sf_i2c_bus_handle_t bus, const sf_pdm_config_t *config,
                               sf_pdm_handle_t *out);
/* Quiesce users first. On failure keep the bus open and retry with the same
 * handle. Always use this function to release a board microphone. */
sf_err_t sf32lb57_lcd_pdm_close(sf_pdm_handle_t mic);

#ifdef __cplusplus
}
#endif
#endif
