#include "components/tca9555/tca9555.h"
#include <assert.h>

static uint8_t regs[8] = {0x81, 0x42, 0xff, 0xff, 0, 0, 0xff, 0xff};
static uint8_t order[8], stuck;
static unsigned writes, fail_at;

sf_err_t sf_i2c_read_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t *value,
                          uint32_t wait_ms)
{
    assert(device->address == 0x20 && reg < sizeof(regs) && wait_ms);
    *value = regs[reg];
    return SF_OK;
}

sf_err_t sf_i2c_write_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t value,
                           uint32_t wait_ms)
{
    assert(device->address == 0x20 && reg >= 2 && reg < sizeof(regs) && wait_ms);
    if (writes + 1 == fail_at) {
        return SF_ERR_NACK;
    }
    order[writes++] = reg;
    regs[reg] = value & ~stuck;
    return SF_OK;
}

int main(void)
{
    const sf_i2c_device_t chip = {.address = 0x20};
    uint16_t levels = 0;
    assert(sf_tca9555_read(&chip, &levels) == SF_OK && levels == 0x4281);
    assert(sf_tca9555_read(&chip, NULL) == SF_ERR_INVALID_ARG);
    assert(sf_tca9555_drive(&chip, 0, 1) == SF_ERR_INVALID_ARG && !writes);

    /* Latches change before directions. Other lines keep their state. */
    assert(sf_tca9555_drive(&chip, 0x8180, 0x0080) == SF_OK && writes == 3);
    assert(order[0] == 3 && order[1] == 6 && order[2] == 7);
    assert(regs[2] == 0xff && regs[3] == 0x7e && regs[6] == 0x7f && regs[7] == 0x7e);
    /* A line that is already in place causes no bus write. */
    assert(sf_tca9555_drive(&chip, 0x0080, 0x0080) == SF_OK && writes == 3);
    assert(sf_tca9555_release(&chip, 0x0100) == SF_OK && regs[7] == 0x7f && writes == 4);

    /* A failed latch leaves the direction alone. A mismatch is an error. */
    fail_at = 5;
    assert(sf_tca9555_drive(&chip, 0x0001, 0) == SF_ERR_NACK && regs[6] == 0x7f);
    fail_at = 0;
    stuck = 2;
    assert(sf_tca9555_drive(&chip, 0x0001, 0) == SF_ERR_IO && regs[6] == 0x7f);
    return 0;
}
