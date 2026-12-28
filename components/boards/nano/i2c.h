#ifndef SF_NANO_I2C_H
#define SF_NANO_I2C_H

#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional expansion wiring. Reserve PA41/PA42 for this bus while in use.
 * The Nano probe and aux outputs use the same pins. */
sf_err_t sf_nano_i2c_open(sf_i2c_bus_handle_t *out);

#ifdef __cplusplus
}
#endif

#endif
