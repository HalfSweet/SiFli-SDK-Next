#include "components/tca9555/tca9555.h"

enum { INPUT0 = 0, OUTPUT0 = 2, CONFIG0 = 6, BUS_WAIT_MS = 20 };

static sf_err_t update(const sf_i2c_device_t *device, uint8_t reg, uint8_t mask, uint8_t value)
{
    uint8_t old, actual;
    sf_err_t err = sf_i2c_read_reg8(device, reg, &old, BUS_WAIT_MS);
    const uint8_t next = (old & ~mask) | (value & mask);
    if (err != SF_OK || next == old) {
        return err;
    }
    err = sf_i2c_write_reg8(device, reg, next, BUS_WAIT_MS);
    if (err == SF_OK) {
        err = sf_i2c_read_reg8(device, reg, &actual, BUS_WAIT_MS);
    }
    return err == SF_OK && actual != next ? SF_ERR_IO : err;
}

static sf_err_t update_pair(const sf_i2c_device_t *device, uint8_t reg, uint16_t mask,
                            uint16_t value)
{
    sf_err_t err = SF_OK;
    for (unsigned port = 0; err == SF_OK && port < 2; ++port) {
        const uint8_t bits = mask >> (8 * port);
        if (bits) {
            err = update(device, reg + port, bits, value >> (8 * port));
        }
    }
    return err;
}

sf_err_t sf_tca9555_read(const sf_i2c_device_t *device, uint16_t *levels)
{
    uint8_t low, high;
    if (!device || !levels) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = sf_i2c_read_reg8(device, INPUT0, &low, BUS_WAIT_MS);
    if (err == SF_OK) {
        err = sf_i2c_read_reg8(device, INPUT0 + 1, &high, BUS_WAIT_MS);
    }
    if (err == SF_OK) {
        *levels = (uint16_t)(low | high << 8);
    }
    return err;
}

sf_err_t sf_tca9555_drive(const sf_i2c_device_t *device, uint16_t mask, uint16_t levels)
{
    if (!device || !mask) {
        return SF_ERR_INVALID_ARG;
    }
    sf_err_t err = update_pair(device, OUTPUT0, mask, levels);
    return err == SF_OK ? update_pair(device, CONFIG0, mask, 0) : err;
}

sf_err_t sf_tca9555_release(const sf_i2c_device_t *device, uint16_t mask)
{
    return device && mask ? update_pair(device, CONFIG0, mask, 0xffff) : SF_ERR_INVALID_ARG;
}
