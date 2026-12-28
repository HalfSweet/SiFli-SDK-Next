/* SF32LB57 HCPU controller configuration and polling master. */
#include "components/clock/clock.h"
#include "components/i2c/internal.h"

enum { PERI_HZ = 48000000 };

/* Polls allowed per byte. One status read takes at least eight HCLK cycles,
 * so a byte gets no less than 8 ms at any clock. */
static uint32_t poll_limit(void)
{
    return SF_CLOCK_HCLK_MAX_HZ / 960;
}

/* Keep each controller independently removable by the linker. */
static controller_state_t state1, state2, state3, state4;
const sf_i2c_hw_t sf_i2c_hw1 = {hwp_i2c1, SF_GATE_I2C1, &state1, I2C1_IRQn, 0};
const sf_i2c_hw_t sf_i2c_hw2 = {hwp_i2c2, SF_GATE_I2C2, &state2, I2C2_IRQn, 1};
const sf_i2c_hw_t sf_i2c_hw3 = {hwp_i2c3, SF_GATE_I2C3, &state3, I2C3_IRQn, 2};
const sf_i2c_hw_t sf_i2c_hw4 = {hwp_i2c4, SF_GATE_I2C4, &state4, I2C4_IRQn, 3};

/* SiFli-SDK 32afb7f63, HAL_I2C_Init. I2C runs from 48 MHz independently of
 * HCLK. Both rates use the fast-mode counter with the digital filter off. */
static uint32_t timing_count(uint32_t clock_hz)
{
    switch (clock_hz) {
    case 100000:
        return (PERI_HZ / 100000 - 6) / 2;
    case 400000:
        return (PERI_HZ / 400000 - 6) / 2;
    default:
        return 0;
    }
}

static void write_timing(I2C_TypeDef *regs, uint32_t count)
{
    /* SLV is reserved for bus reset. Leave the high-speed counters and all
     * WCR fields outside CNT untouched. The unit must be disabled here. */
    MODIFY_REG(regs->LCR, I2C_LCR_FLV | I2C_LCR_SLV, (count << I2C_LCR_FLV_Pos) | I2C_LCR_SLV);
    MODIFY_REG(regs->WCR, I2C_WCR_CNT, (count / 2u - 3u) << I2C_WCR_CNT_Pos);
}

static bool idle(I2C_TypeDef *regs)
{
    const uint32_t lines = I2C_BMR_SDA | I2C_BMR_SCL;
    return READ_BIT(regs->BMR, lines) == lines && !(ll_i2c_get_status(regs) & BUSY);
}

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    if (!hw) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t count = timing_count(clock_hz);
    if (!count) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (hw->state->count) {
        return SF_ERR_BUSY;
    }
    sf_clock_enable(hw->gate);
    sf_clock_reset(hw->gate);
    I2C_TypeDef *regs = hw->regs;
    WRITE_REG(regs->CR, I2C_CR_SCLE | LL_I2C_MODE_FAST);
    ll_i2c_disable_all_irqs(regs);
    write_timing(regs, count);
    ll_i2c_enable(regs);
    /* A device can hold SDA or SCL low. */
    if (!idle(regs)) {
        ll_i2c_disable(regs);
        sf_clock_disable(hw->gate);
        return SF_ERR_BUSY;
    }
    hw->state->count = count;
    return SF_OK;
}

/* A master abort can still be emitting STOP after an error or cancellation.
 * Wait for our unit, never another master's bus, with the same bound as a byte. */
static void wait_stopped(I2C_TypeDef *regs)
{
    for (uint32_t left = poll_limit(); left; --left) {
        if (!(ll_i2c_get_status(regs) & I2C_SR_UB)) {
            break;
        }
    }
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    if (hw && hw->state->count) {
        wait_stopped(hw->regs);
        ll_i2c_disable(hw->regs);
        sf_clock_disable(hw->gate);
        hw->state->count = 0;
    }
}

static sf_err_t transfer_byte(I2C_TypeDef *regs, uint8_t data, uint32_t command, uint8_t *received)
{
    const uint32_t done = received ? I2C_SR_RF : I2C_SR_TE;
    ll_i2c_clear_status(regs, ERRORS | I2C_SR_RF | I2C_SR_TE | I2C_SR_MSD);
    if (!received) {
        /* Stage DBR first. A single TCR write starts the byte with START/STOP already set. */
        ll_i2c_write_data(regs, data);
    }
    ll_i2c_write_tcr(regs, I2C_TCR_TB | command);
    sf_err_t error = SF_ERR_TIMEOUT;
    for (uint32_t left = poll_limit(); left; --left) {
        uint32_t status = ll_i2c_get_status(regs);
        /* A missing ACK also latches BED a few cycles after TE. */
        if (!received && (status & I2C_SR_TE) && (status & I2C_SR_NACK) &&
            !(status & (ERRORS & ~I2C_SR_BED))) {
            error = SF_ERR_NACK;
            break;
        }
        if (status & ERRORS) {
            error = SF_ERR_IO;
            break;
        }
        if (!(status & done) || ((command & I2C_TCR_STOP) && (status & BUSY))) {
            continue;
        }
        if (received) {
            *received = ll_i2c_receive_byte(regs);
        }
        return SF_OK;
    }
    ll_i2c_write_tcr(regs, I2C_TCR_MA);
    wait_stopped(regs); /* The next transfer needs an idle bus. */
    return error;
}

sf_err_t sf_i2c_hw_prepare(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                           const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    if (!hw || address >= 0x80 || (!tx_size && !rx_size) || (tx_size && !tx) || (rx_size && !rx)) {
        return SF_ERR_INVALID_ARG;
    }
    uint32_t count = timing_count(clock_hz);
    if (!count) {
        return SF_ERR_NOT_SUPPORTED;
    }
    I2C_TypeDef *regs = hw->regs;
    if (!hw->state->count || !ll_i2c_is_enabled(regs)) {
        return SF_ERR_INVALID_STATE;
    }
    if (!idle(regs)) {
        return SF_ERR_BUSY;
    }
    /* The owner holds the controller lock across timing changes and the whole
     * transaction. Never disable the unit between a START and repeated START. */
    if (count != hw->state->count) {
        ll_i2c_disable(regs);
        write_timing(regs, count);
        ll_i2c_enable(regs);
        hw->state->count = count;
        if (!idle(regs)) {
            return SF_ERR_BUSY;
        }
    }
    return SF_OK;
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    sf_err_t err = sf_i2c_hw_prepare(hw, clock_hz, address, tx, tx_size, rx, rx_size);
    if (err != SF_OK) {
        return err;
    }
    I2C_TypeDef *regs = hw->regs;
    if (tx_size) {
        err = transfer_byte(regs, address << 1, I2C_TCR_START, NULL);
        for (size_t i = 0; i < tx_size && err == SF_OK; ++i) {
            uint32_t end = i + 1 == tx_size && !rx_size ? I2C_TCR_STOP : 0;
            err = transfer_byte(regs, tx[i], end, NULL);
        }
    }
    if (rx_size && err == SF_OK) {
        err = transfer_byte(regs, (address << 1) | LL_I2C_ADDR_DIR_READ, I2C_TCR_START, NULL);
        for (size_t i = 0; i < rx_size && err == SF_OK; ++i) {
            uint32_t end = i + 1 == rx_size ? I2C_TCR_STOP | I2C_TCR_NACK : 0;
            err = transfer_byte(regs, 0, end, &rx[i]);
        }
    }
    return err;
}
