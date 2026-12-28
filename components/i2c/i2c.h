#ifndef SF_I2C_HW_H
#define SF_I2C_HW_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_i2c_hw sf_i2c_hw_t;

extern const sf_i2c_hw_t sf_i2c_hw1;
extern const sf_i2c_hw_t sf_i2c_hw2;
extern const sf_i2c_hw_t sf_i2c_hw3;
extern const sf_i2c_hw_t sf_i2c_hw4;

/* Route SCL and SDA before opening. One owner serializes access to each controller,
 * including clock changes. Supported bus speeds are 100000 and 400000 Hz. */
sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz);
void sf_i2c_hw_close(const sf_i2c_hw_t *hw);

/* Unshifted 7-bit address. A nonempty TX followed by RX uses repeated START.
 * Hold the bus lock from speed selection through the final STOP. */
sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size);

/* Reserve the controller exclusively through completion in IRQ context or
 * synchronous cancellation. Do not poll, close or retime it in the meantime.
 * No callback occurs on rejection or cancellation. */
typedef void (*sf_i2c_hw_done_t)(void *context, sf_err_t result);
sf_err_t sf_i2c_hw_transfer_async(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                                  const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size,
                                  sf_i2c_hw_done_t done, void *context);
void sf_i2c_hw_cancel(const sf_i2c_hw_t *hw);
/* Data bytes left in the interrupt transfer. Never grows during a transfer. */
size_t sf_i2c_hw_remaining(const sf_i2c_hw_t *hw);

#ifdef __cplusplus
}
#endif
#endif
