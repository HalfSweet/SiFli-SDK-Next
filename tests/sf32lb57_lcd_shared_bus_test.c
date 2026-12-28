/* Exercise both clients with the SDK's I2C core and a simulated controller. */
#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/boards/sf32lb57-lcd/rgb.h"
#include "components/i2c/i2c.h"
#include "components/pinmux/pinmux.h"
#include "components/runtime/time.h"
#include "components/sht30/sht30.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

enum { INPUT1 = 1, OUTPUT1 = 3, CONFIG1 = 5, ID = 0x10, MODE1 = 0x13, GREEN = 1u << 2 };
static uint8_t regs[32] = {[OUTPUT1] = 0xff, [CONFIG1] = 0xff};
static sf32lb57_lcd_rgb_handle_t rgb;
static bool present, converting, ready;
static uint8_t fail_write;
static unsigned transfers;
/* 0x6666 gives 25 C and 0x9999 gives 60 percent RH. Each word has its own CRC. */
static uint8_t frame[] = {0x66, 0x66, 0x93, 0x99, 0x99, 0xbe};

struct sf_i2c_hw {
    unsigned number;
};
const sf_i2c_hw_t sf_i2c_hw1 = {1}, sf_i2c_hw2 = {2}, sf_i2c_hw3 = {3}, sf_i2c_hw4 = {4};

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    CHECK(hw == &sf_i2c_hw1 && clock_hz == 100000);
    /* The controller samples the bus on open. Both input buffers and pull-ups
     * must already be active, with SF57 matrix selectors 16 and 17. */
    sf_pin_state_t scl, sda;
    CHECK(sf_pin_save(SF_PA22, &scl) == SF_OK && (scl.value & 0x7ff) == 0x710);
    CHECK(sf_pin_save(SF_PA23, &sda) == SF_OK && (sda.value & 0x7ff) == 0x711);
    return SF_OK;
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    CHECK(hw == &sf_i2c_hw1 && !converting && !ready);
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    CHECK(hw == &sf_i2c_hw1);
    CHECK(clock_hz == (address == 0x45 ? 400000 : 100000));
    ++transfers;
    if (address == 0x59) {
        CHECK(tx && tx_size && tx[0] < sizeof(regs));
        if (rx_size) {
            CHECK(tx_size == 1 && rx_size == 1);
            *rx = tx[0] == INPUT1 ? regs[OUTPUT1] : regs[tx[0]];
        } else {
            CHECK(tx_size == 2 && (tx[0] == OUTPUT1 || tx[0] == MODE1 || tx[0] == CONFIG1));
            if (tx[0] == fail_write) {
                return SF_ERR_IO;
            }
            regs[tx[0]] = tx[1];
        }
        return SF_OK;
    }
    if ((address != 0x44 && address != 0x45) || !present) {
        return SF_ERR_NACK;
    }
    if (tx_size) {
        CHECK(!converting && !ready && !rx_size && tx_size == 2 && tx[0] == 0x24 && tx[1] == 0);
        converting = true;
    } else {
        CHECK(ready && rx_size == sizeof(frame));
        memcpy(rx, frame, sizeof(frame));
        ready = false;
    }
    return SF_OK;
}

void sf_sleep_ms(uint32_t ms)
{
    /* Run a competing client during the sensor's conversion interval. */
    CHECK(ms >= 16 && converting);
    bool on;
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true) == SF_OK);
    CHECK(!(regs[OUTPUT1] & GREEN) && !(regs[CONFIG1] & GREEN) && (regs[MODE1] & GREEN));
    CHECK(sf32lb57_lcd_rgb_read(rgb, SF32LB57_LCD_GREEN, &on) == SF_OK && on);
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, false) == SF_OK);
    CHECK(regs[OUTPUT1] == 0xff);
    CHECK(sf32lb57_lcd_rgb_read(rgb, SF32LB57_LCD_GREEN, &on) == SF_OK && !on);
    converting = false;
    ready = true;
}

int main(void)
{
    sf_i2c_bus_handle_t bus;
    CHECK(sf32lb57_lcd_i2c_open(NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf32lb57_lcd_i2c_open(&bus) == SF_OK);
    const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
    CHECK(transfers == 0);
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_ERR_IO && !rgb);
    regs[ID] = 0x23;
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_OK);

    sht30_sample_t sample = {0};
    CHECK(sht30_measure(NULL, &sample) == SF_ERR_INVALID_ARG);
    CHECK(sht30_measure(&sensor, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sht30_measure(&sensor, &sample) == SF_ERR_NACK);
    present = true;
    CHECK(sht30_measure(&sensor, &sample) == SF_OK);
    CHECK(sample.temperature_mc == 25000 && sample.humidity_milli_pct == 60000);
    /* The second sensor's per-transfer rate must survive the RGB transaction
     * in sf_sleep_ms() without changing the bus default. */
    const sf_i2c_device_t second = {.bus = bus, .address = 0x45, .clock_hz = 400000};
    CHECK(sht30_measure(&second, &sample) == SF_OK);
    for (unsigned i = 2; i < sizeof(frame); i += 3) {
        frame[i] ^= 1;
        sample = (sht30_sample_t){.temperature_mc = -5000, .humidity_milli_pct = 75000};
        CHECK(sht30_measure(&sensor, &sample) == SF_ERR_IO);
        CHECK(sample.temperature_mc == -5000 && sample.humidity_milli_pct == 75000);
        frame[i] ^= 1;
    }

    /* Retain the expander and its saved state until restoration succeeds. */
    fail_write = CONFIG1;
    CHECK(sf32lb57_lcd_rgb_close(rgb) == SF_ERR_IO);
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true) == SF_ERR_INVALID_STATE);
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_ERR_BUSY);
    fail_write = 0;
    CHECK(sf32lb57_lcd_rgb_close(rgb) == SF_OK);
    CHECK(regs[OUTPUT1] == 0xff && regs[CONFIG1] == 0xff && !regs[MODE1]);

    /* A failed first write still owns the partially changed latch and mode. */
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_OK);
    fail_write = CONFIG1;
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true) == SF_ERR_IO);
    CHECK(!(regs[OUTPUT1] & GREEN) && (regs[MODE1] & GREEN));
    fail_write = 0;
    CHECK(sf32lb57_lcd_rgb_close(rgb) == SF_OK);
    CHECK(regs[OUTPUT1] == 0xff && regs[CONFIG1] == 0xff && !regs[MODE1]);
    CHECK(sf_i2c_close(bus) == SF_OK);
    puts("PASS: SHT30 and RGB share one I2C bus");
    return 0;
}
