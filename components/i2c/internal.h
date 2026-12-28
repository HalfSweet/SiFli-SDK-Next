#ifndef SF_I2C_HW_INTERNAL_H
#define SF_I2C_HW_INTERNAL_H

#include "components/clock/gate.h"
#include "components/i2c/i2c.h"
#include "ll_i2c.h"
#include <stdbool.h>

enum {
    BUSY = I2C_SR_UB | I2C_SR_IBB,
    ERRORS = I2C_SR_ALD | I2C_SR_BED | I2C_SR_EBB | I2C_SR_OF | I2C_SR_UF,
};

typedef struct {
    uint16_t count; /* Zero while closed. */
} controller_state_t;

struct sf_i2c_hw {
    I2C_TypeDef *regs;
    sf_gate_t gate;
    controller_state_t *state;
    IRQn_Type irq;
    uint8_t slot;
};

sf_err_t sf_i2c_hw_prepare(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                           const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size);

#endif
