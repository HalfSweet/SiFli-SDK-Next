#ifndef SF_MOSAICO_I2C_H
#define SF_MOSAICO_I2C_H

#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Route I2C2 to PA24/PA25 and open once in the owning task. The bus serves the
 * TCA9555 expander at 0x20, the AW32001 charger at 0x49 and the sensors. Its
 * pull-ups hang on the sensor supply, which the expander switches.
 * Keep the bus open until all clients finish, then call sf_i2c_close(). */
sf_err_t sf_mosaico_i2c_open(sf_i2c_bus_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
