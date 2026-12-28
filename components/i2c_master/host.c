/* Host tests model the controller as one complete transaction. Finish each
 * interrupt transfer at once unless the test supplies its own interrupt model. */
#include "components/i2c/i2c.h"

sf_err_t sf_i2c_hw_transfer_async(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                                  const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size,
                                  sf_i2c_hw_done_t done, void *context)
{
    done(context, sf_i2c_hw_transfer(hw, clock_hz, address, tx, tx_size, rx, rx_size));
    return SF_OK;
}

void sf_i2c_hw_cancel(const sf_i2c_hw_t *hw)
{
    (void)hw;
}

size_t sf_i2c_hw_remaining(const sf_i2c_hw_t *hw)
{
    (void)hw;
    return 0;
}
