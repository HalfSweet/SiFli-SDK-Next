#ifndef SF_MOSAICO_DISPLAY_H
#define SF_MOSAICO_DISPLAY_H

#include "components/co5300/co5300.h"
#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { SF_MOSAICO_WIDTH = SF_H0214F002_WIDTH, SF_MOSAICO_HEIGHT = SF_H0214F002_HEIGHT };

/* One owner powers and opens the 480x480 panel. bus is the open I2C2 bus of
 * sf_mosaico_i2c_open(), which reaches the expander. Keep it open until close.
 * Use the CO5300 APIs for drawing and brightness. Brightness starts at zero.
 * If close fails, retry with the same panel handle. */
sf_err_t sf_mosaico_display_open(sf_i2c_bus_handle_t bus, sf_co5300_handle_t *out);
sf_err_t sf_mosaico_display_close(sf_co5300_handle_t panel);

#ifdef __cplusplus
}
#endif
#endif
