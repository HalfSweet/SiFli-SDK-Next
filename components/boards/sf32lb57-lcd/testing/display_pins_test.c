#include "components/boards/sf32lb57-lcd/display_pins.h"
#include "components/boards/sf32lb57-lcd/rgb.h"
#include "components/i2c/i2c.h"
#include "components/pinmux/pad.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

enum { IN = 1, OUT = 3, DIR = 5, ID = 0x10, MODE = 0x13, RESET = 0x80, GREEN = 4 };
enum { OUT0 = 2, DIR0 = 4, MODE0 = 0x12, POWER = 0x10 };
static const uint8_t initial[32] = {[OUT0] = 0xa4, [DIR0] = 0xd3, [MODE0] = 0xe1, [ID] = 0x23,
                                    [OUT] = 0xd5,  [DIR] = 0xf7,  [MODE] = 0x23};
static uint8_t regs[sizeof(initial)];
static uint32_t pads[SF_PA57 + 1], original[SF_PA57 + 1];
static sf_pad_t fail_save, fail_config, fail_restore;
static uint8_t fail_write;

struct sf_i2c_hw {
    unsigned index;
};
const sf_i2c_hw_t sf_i2c_hw1 = {1}, sf_i2c_hw2 = {2}, sf_i2c_hw3 = {3}, sf_i2c_hw4 = {4};

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    CHECK(clock_hz == 100000 && hw == &sf_i2c_hw1);
    return SF_OK;
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    CHECK(hw == &sf_i2c_hw1);
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    CHECK(hw == &sf_i2c_hw1 && clock_hz == 100000 && address == 0x59);
    CHECK(tx && tx_size && tx[0] < sizeof(regs));
    const uint8_t reg = tx[0];
    if (rx_size) {
        CHECK(tx_size == 1 && rx_size == 1);
        *rx = reg <= IN ? regs[reg + 2] : regs[reg];
    } else {
        CHECK(tx_size == 2);
        if (reg == DIR0 || reg == OUT0 || reg == MODE0) {
            CHECK(!((tx[1] ^ regs[reg]) & ~POWER));
        } else {
            CHECK(reg == DIR || reg == OUT || reg == MODE);
            CHECK(!((tx[1] ^ regs[reg]) & ~(RESET | GREEN)));
        }
        if (fail_write == reg) {
            return SF_ERR_IO;
        }
        regs[reg] = tx[1];
    }
    return SF_OK;
}

sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out)
{
    out->value = pads[pad];
    return pad == fail_save ? SF_ERR_IO : SF_OK;
}

sf_err_t sf_pin_hw_restore(sf_pad_t pad, const sf_pin_state_t *saved)
{
    if (pad == fail_restore) {
        return SF_ERR_IO;
    }
    pads[pad] = saved->value;
    return SF_OK;
}

sf_err_t sf_pin_hw_apply(sf_pad_t pad, const sf_pin_route_t *route, const sf_pin_config_t *cfg)
{
    CHECK(!(regs[OUT] & RESET) && !(regs[DIR] & RESET) && (regs[MODE] & RESET));
    pads[pad] = pin_update(pads[pad], route, cfg, 0xff, 8, false);
    return pad == fail_config ? SF_ERR_IO : SF_OK;
}

static void check_restored(void)
{
    CHECK(!memcmp(regs, initial, sizeof(regs)));
    CHECK(!memcmp(pads, original, sizeof(pads)));
}

static void test_rollback(sf_i2c_bus_handle_t bus)
{
    sf32lb57_lcd_display_pins_t pins = {0};
    regs[ID] = 0;
    CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_ERR_IO);
    regs[ID] = initial[ID];
    const uint8_t writes[] = {OUT, MODE, DIR};
    for (size_t i = 0; i < sizeof(writes); ++i) {
        fail_write = writes[i];
        CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_ERR_IO);
        check_restored();
    }
    fail_write = 0;
    const sf_pad_t wired[] = {SF_PA29, SF_PA39, SF_PA38, SF_PA37, SF_PA30, SF_PA31};
    for (size_t i = 0; i < sizeof(wired) / sizeof(wired[0]); ++i) {
        fail_save = wired[i];
        CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_ERR_IO);
        check_restored();
        fail_save = 0;
        fail_config = wired[i];
        CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_ERR_IO);
        check_restored();
        fail_config = 0;
    }

    fail_config = SF_PA31;
    fail_restore = SF_PA30;
    CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_ERR_IO);
    CHECK(pads[SF_PA31] == original[SF_PA31] && pads[SF_PA30] != original[SF_PA30]);
    fail_config = fail_restore = 0;
    fail_write = DIR;
    CHECK(sf32lb57_lcd_display_pins_close(&pins) == SF_ERR_IO);
    CHECK(sf32lb57_lcd_display_reset(&pins, false) == SF_ERR_INVALID_STATE);
    fail_write = 0;
    CHECK(sf32lb57_lcd_display_pins_close(&pins) == SF_OK);
    check_restored();
}

static void *toggle_led(void *arg)
{
    for (unsigned n = 0; n < 100; ++n) {
        CHECK(sf32lb57_lcd_rgb_write(arg, SF32LB57_LCD_GREEN, n & 1u) == SF_OK);
    }
    return NULL;
}

static void test_coexistence(sf_i2c_bus_handle_t bus)
{
    sf32lb57_lcd_display_pins_t pins = {0}, other = {0};
    sf32lb57_lcd_rgb_handle_t rgb;
    /* The same bit index on two ports is independent. Reserve P0.2 as
     * well as P0.4, but only drive the actual microphone enable. */
    sf32lb57_lcd_expander_t power = {0}, duplicate = {0};
    CHECK(sf32lb57_lcd_expander_open(&power, bus, SF_AW9523_PORT0, GREEN | POWER) == SF_OK);
    CHECK(sf32lb57_lcd_expander_open(&duplicate, bus, SF_AW9523_PORT0, POWER) == SF_ERR_BUSY);
    CHECK(sf32lb57_lcd_expander_write(&power, POWER, true) == SF_OK);
    CHECK(sf32lb57_lcd_display_reset(&pins, true) == SF_ERR_INVALID_STATE);
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_OK);
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true) == SF_OK);
    CHECK(sf32lb57_lcd_display_pins_open(&pins, bus) == SF_OK);
    CHECK(sf32lb57_lcd_display_pins_open(&other, bus) == SF_ERR_BUSY);
    CHECK(sf32lb57_lcd_display_pins_close(&other) == SF_OK);
    CHECK(!(regs[OUT] & (RESET | GREEN)));
    CHECK((pads[SF_PA29] & 0x7ff) == 123);
    CHECK((pads[SF_PA31] & 0x67ff) == (0x6000 | 124));
    CHECK((pads[SF_PA39] & 0x67ff) == (0x2400 | 127));
    CHECK((pads[SF_PA38] & 0x67ff) == (0x2400 | 128));
    CHECK((pads[SF_PA37] & 0x67ff) == (0x2400 | 129));
    CHECK((pads[SF_PA30] & 0x67ff) == (0x2400 | 130));
    CHECK(pads[SF_PA28] == original[SF_PA28] && pads[SF_PA45] == original[SF_PA45]);
    pthread_t thread;
    CHECK(!pthread_create(&thread, NULL, toggle_led, rgb));
    for (unsigned n = 0; n < 100; ++n) {
        CHECK(sf32lb57_lcd_display_reset(&pins, n & 1u) == SF_OK);
    }
    CHECK(!pthread_join(thread, NULL));
    CHECK(!(regs[OUT] & (RESET | GREEN)));

    CHECK(sf32lb57_lcd_rgb_close(rgb) == SF_OK);
    CHECK((regs[OUT] & (RESET | GREEN)) == GREEN);
    CHECK(sf32lb57_lcd_display_reset(&pins, false) == SF_OK && (regs[OUT] & RESET));
    CHECK(sf32lb57_lcd_rgb_open(bus, &rgb) == SF_OK);
    CHECK(sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true) == SF_OK);
    CHECK(sf32lb57_lcd_display_pins_close(&pins) == SF_OK);
    CHECK((regs[OUT] & (RESET | GREEN)) == RESET);
    bool on;
    CHECK(sf32lb57_lcd_rgb_read(rgb, SF32LB57_LCD_GREEN, &on) == SF_OK && on);
    CHECK(sf32lb57_lcd_rgb_close(rgb) == SF_OK);
    CHECK(sf32lb57_lcd_expander_read(&power, POWER, &on) == SF_OK && on);
    CHECK(sf32lb57_lcd_expander_close(&power) == SF_OK);
    check_restored();
}

int main(void)
{
    sf_i2c_bus_handle_t bus;
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    CHECK(sf_i2c_open(&sf_i2c1, &config, &bus) == SF_OK);
    memcpy(regs, initial, sizeof(regs));
    for (unsigned i = 0; i <= SF_PA57; ++i) {
        original[i] = pads[i] = 0x7700 + i;
    }
    test_rollback(bus);
    test_coexistence(bus);
    CHECK(sf_i2c_close(bus) == SF_OK);
    return 0;
}
