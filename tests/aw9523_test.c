/* Exercise both expander ports against an in-memory I2C target. */
#include "components/aw9523/aw9523.h"
#include "components/i2c/i2c.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

enum { IN = 1, OUT = 3, DIR = 5, ID = 0x10, MODE = 0x13, RGB = 0x0e };
static uint8_t regs[32];
static uint8_t failed_reg = UINT8_MAX, stuck, ignore_reg, allowed;
static unsigned writes;
static unsigned port_offset;
static bool unsafe;

static bool read8(uint8_t address, uint8_t reg, uint8_t *value)
{
    if (address != 0x59 || reg >= sizeof(regs) || reg == failed_reg) {
        return false;
    }
    *value = reg <= IN ? regs[reg + 2] ^ stuck : regs[reg];
    return true;
}

static bool write8(uint8_t address, uint8_t reg, uint8_t value)
{
    ++writes;
    if (address != 0x59 ||
        (reg + port_offset != DIR && reg + port_offset != OUT && reg + port_offset != MODE) ||
        ((regs[reg] ^ value) & ~allowed)) {
        unsafe = true;
        return false;
    }
    if (reg != ignore_reg) {
        regs[reg] = value;
    }
    return true;
}

struct sf_i2c_hw {
    unsigned number;
};
const sf_i2c_hw_t sf_i2c_hw1 = {1}, sf_i2c_hw2 = {2}, sf_i2c_hw3 = {3}, sf_i2c_hw4 = {4};

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    return hw == &sf_i2c_hw1 && clock_hz == 100000 ? SF_OK : SF_ERR_NOT_SUPPORTED;
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    (void)hw;
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    if (hw != &sf_i2c_hw1 || clock_hz != 100000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (tx_size == 1 && rx_size == 1) {
        return read8(address, tx[0], rx) ? SF_OK : SF_ERR_IO;
    }
    if (tx_size == 2 && rx_size == 0) {
        return write8(address, tx[0], tx[1]) ? SF_OK : SF_ERR_IO;
    }
    return SF_ERR_INVALID_ARG;
}

int main(void)
{
    sf_i2c_bus_handle_t bus;
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    CHECK(sf_i2c_open(&sf_i2c1, &config, &bus) == SF_OK);
    sf_aw9523_t chip = {.device = {.bus = bus, .address = 0x59}};
    bool high = false;
    CHECK(!sf_aw9523_probe(&chip, SF_AW9523_PORT1));
    CHECK(!sf_aw9523_open(&chip, 2, true));
    CHECK(writes == 0);
    regs[ID] = 0x23;
    /* All combinations of the neighbouring controls, including the LCD reset bit. */
    for (unsigned value = 0; value <= 255; ++value) {
        uint8_t snapshot[sizeof(regs)];
        regs[OUT] = value;
        regs[DIR] = ~value;
        regs[MODE] = value ^ 0x55;
        memcpy(snapshot, regs, sizeof(regs));
        CHECK(sf_aw9523_probe(&chip, SF_AW9523_PORT1));
        CHECK(!sf_aw9523_open(&chip, 0, true));
        CHECK(!sf_aw9523_open(&chip, RGB, true));
        CHECK(!sf_aw9523_write(&chip, 2, false));
        allowed = 0;
        for (unsigned mask = 2; mask <= 8; mask <<= 1) {
            allowed |= mask;
            CHECK(sf_aw9523_open(&chip, mask, true));
            CHECK(!sf_aw9523_open(&chip, mask, true));
            CHECK(!sf_aw9523_probe(&chip, SF_AW9523_PORT1));
            CHECK((regs[MODE] & mask) && !(regs[DIR] & mask));
            CHECK(sf_aw9523_read(&chip, mask, &high) && high);
            CHECK(sf_aw9523_write(&chip, mask, false));
            CHECK(sf_aw9523_read(&chip, mask, &high) && !high);
            stuck = mask;
            CHECK(!sf_aw9523_read(&chip, mask, &high));
            stuck = 0;
        }
        CHECK(!sf_aw9523_write(&chip, 0x80, true));
        CHECK(sf_aw9523_restore(&chip));
        CHECK(memcmp(snapshot, regs, sizeof(regs)) == 0);
        CHECK(!unsafe && !chip.claimed);
    }
    /* A partial open must still be reversible, including a failed restore attempt. */
    allowed = 8;
    regs[OUT] = regs[MODE] = 0;
    regs[DIR] = 0xff;
    CHECK(sf_aw9523_probe(&chip, SF_AW9523_PORT1));
    ignore_reg = DIR;
    CHECK(!sf_aw9523_open(&chip, 8, true));
    CHECK(chip.claimed && regs[OUT] == 8 && regs[MODE] == 8);
    ignore_reg = 0;
    failed_reg = OUT;
    CHECK(!sf_aw9523_restore(&chip));
    CHECK(chip.claimed && regs[MODE] == 0);
    failed_reg = UINT8_MAX;
    CHECK(sf_aw9523_restore(&chip));
    CHECK(!unsafe && !chip.claimed && regs[OUT] == 0 && regs[DIR] == 0xff);
    /* Same bit number on two ports. Port 0 inherits its global drive mode. */
    sf_aw9523_t power = {.device = chip.device};
    allowed = 0x10;
    regs[0x11] = 0xa5;
    regs[2] = 0xe5;
    regs[4] = 0x5a;
    regs[0x12] = 0x83;
    uint8_t saved[sizeof(regs)];
    memcpy(saved, regs, sizeof(regs));
    CHECK(!sf_aw9523_probe(&power, (sf_aw9523_port_t)2));
    CHECK(sf_aw9523_probe(&chip, SF_AW9523_PORT1));
    CHECK(sf_aw9523_open(&chip, allowed, true));
    port_offset = 1;
    CHECK(sf_aw9523_probe(&power, SF_AW9523_PORT0));
    CHECK(sf_aw9523_open(&power, allowed, true));
    CHECK(!sf_aw9523_probe(&power, SF_AW9523_PORT1));
    CHECK(regs[2] == 0xf5 && regs[4] == 0x4a && regs[0x12] == 0x93);
    CHECK(sf_aw9523_read(&power, allowed, &high) && high);
    stuck = allowed;
    CHECK(!sf_aw9523_read(&power, allowed, &high));
    stuck = 0;
    CHECK(sf_aw9523_write(&power, allowed, false));
    CHECK(sf_aw9523_read(&power, allowed, &high) && !high);
    CHECK(sf_aw9523_restore(&power));
    CHECK(sf_aw9523_read(&chip, allowed, &high) && high);
    port_offset = 0;
    CHECK(sf_aw9523_restore(&chip));
    CHECK(!unsafe && memcmp(saved, regs, sizeof(regs)) == 0);
    CHECK(sf_i2c_close(bus) == SF_OK);
    return 0;
}
