#ifndef SF32LB58_CORE_I2C_H
#define SF32LB58_CORE_I2C_H

#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the display touch I2C4 bus on PA60 (SCL) and PA59 (SDA) at 400 kHz. */
sf_err_t sf32lb58_core_touch_i2c_open(sf_i2c_bus_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
