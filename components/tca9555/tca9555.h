#ifndef SF_TCA9555_H
#define SF_TCA9555_H

#include "components/i2c_master/i2c_master.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 16-line I2C expander. Bits 0-7 are P00-P07 and bits 8-15 are P10-P17.
 * Initialize device with an open bus and the 7-bit address 0x20-0x27.
 * The chip has no ID register, so any device at the address is accepted.
 * Each call combines several transfers. Serialize the calls for one chip. */

/* Read the levels on all lines. */
sf_err_t sf_tca9555_read(const sf_i2c_device_t *device, uint16_t *levels);
/* Drive the lines in mask to levels and leave the others unchanged. Sets the
 * latch before the direction, so a line changes once. Verifies both registers. */
sf_err_t sf_tca9555_drive(const sf_i2c_device_t *device, uint16_t mask, uint16_t levels);
/* Turn the lines in mask into inputs. */
sf_err_t sf_tca9555_release(const sf_i2c_device_t *device, uint16_t mask);

#ifdef __cplusplus
}
#endif
#endif
