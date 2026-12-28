#include "components/aw9523/aw9523.h"

enum { BUS_WAIT_MS = 20 };
enum { INPUT0 = 0, OUTPUT0 = 2, CONFIG0 = 4, ID = 0x10, MODE0 = 0x12 };

static bool read_reg(sf_aw9523_t *chip, uint8_t reg, uint8_t *value)
{
    return sf_i2c_read_reg8(&chip->device, reg, value, BUS_WAIT_MS) == SF_OK;
}

static bool update(sf_aw9523_t *chip, uint8_t reg, uint8_t mask, uint8_t value)
{
    uint8_t old;
    if (!read_reg(chip, reg, &old)) {
        return false;
    }
    uint8_t next = (old & ~mask) | (value & mask);
    if (old == next) {
        return true;
    }
    uint8_t actual;
    return sf_i2c_write_reg8(&chip->device, reg, next, BUS_WAIT_MS) == SF_OK &&
           read_reg(chip, reg, &actual) && actual == next;
}

bool sf_aw9523_probe(sf_aw9523_t *chip, sf_aw9523_port_t port)
{
    uint8_t id;
    if (!chip || (port != SF_AW9523_PORT0 && port != SF_AW9523_PORT1) || chip->claimed) {
        return false;
    }
    chip->port = port;
    chip->ready = read_reg(chip, ID, &id) && id == 0x23 &&
                  read_reg(chip, OUTPUT0 + chip->port, &chip->saved_output) &&
                  read_reg(chip, MODE0 + chip->port, &chip->saved_mode) &&
                  read_reg(chip, CONFIG0 + chip->port, &chip->saved_config);
    return chip->ready;
}

bool sf_aw9523_open(sf_aw9523_t *chip, uint8_t mask, bool initial)
{
    if (!chip || !chip->ready || !mask || (mask & (mask - 1u)) || (mask & chip->claimed)) {
        return false;
    }
    chip->claimed |= mask; /* Roll back even a partially completed open. */
    return update(chip, OUTPUT0 + chip->port, mask, initial ? mask : 0) &&
           update(chip, MODE0 + chip->port, mask, mask) &&
           update(chip, CONFIG0 + chip->port, mask, 0);
}

bool sf_aw9523_write(sf_aw9523_t *chip, uint8_t mask, bool high)
{
    return chip && mask && (chip->claimed & mask) == mask &&
           update(chip, OUTPUT0 + chip->port, mask, high ? mask : 0);
}

bool sf_aw9523_read(sf_aw9523_t *chip, uint8_t mask, bool *high)
{
    uint8_t output, input;
    if (!chip || !high || !mask || (chip->claimed & mask) != mask ||
        !read_reg(chip, OUTPUT0 + chip->port, &output) ||
        !read_reg(chip, INPUT0 + chip->port, &input) || ((output ^ input) & mask)) {
        return false;
    }
    *high = (output & mask) == mask;
    return true;
}

bool sf_aw9523_restore(sf_aw9523_t *chip)
{
    if (!chip) {
        return false;
    }
    uint8_t mask = chip->claimed;
    if (!mask) {
        return true;
    }
    /* Release any pins that used to be inputs before restoring their latch. */
    bool ok = update(chip, CONFIG0 + chip->port, mask, chip->saved_config);
    ok = update(chip, OUTPUT0 + chip->port, mask, chip->saved_output) && ok;
    ok = update(chip, MODE0 + chip->port, mask, chip->saved_mode) && ok;
    if (ok) {
        chip->claimed = 0;
        chip->ready = false;
    }
    return ok;
}
