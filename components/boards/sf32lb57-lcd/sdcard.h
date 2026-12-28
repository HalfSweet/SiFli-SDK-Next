#ifndef SF32LB57_LCD_SDCARD_H
#define SF32LB57_LCD_SDCARD_H

#include "components/sdcard/sdcard.h"

#ifdef __cplusplus
extern "C" {
#endif

/* SDMMC1 in one-wire mode on PA08..PA10. Supply a powered SD card.
 * Serialize board opens and closes. Retain the handle on a failed close. */
sf_err_t sf32lb57_lcd_sdcard_open(sf_sdcard_handle_t *out);
sf_err_t sf32lb57_lcd_sdcard_close(sf_sdcard_handle_t card);

#ifdef __cplusplus
}
#endif
#endif
