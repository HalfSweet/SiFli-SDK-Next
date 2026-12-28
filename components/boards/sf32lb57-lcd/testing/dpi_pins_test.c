#include "components/boards/sf32lb57-lcd/display_pins.h"
#include "components/i2c/i2c.h"
#include "components/timer/pwm.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

enum { OUT = 3, DIR = 5, ID = 0x10, MODE = 0x13 };
static uint8_t regs[32] = {[OUT] = 0xff, [DIR] = 0xff, [ID] = 0x23};
static unsigned transfers;

struct sf_i2c_hw {
    unsigned index;
};
const sf_i2c_hw_t sf_i2c_hw1 = {1}, sf_i2c_hw2 = {2}, sf_i2c_hw3 = {3}, sf_i2c_hw4 = {4};

sf_err_t sf_i2c_hw_open(const sf_i2c_hw_t *hw, uint32_t clock_hz)
{
    CHECK(hw == &sf_i2c_hw1 && clock_hz == 100000);
    return SF_OK;
}

void sf_i2c_hw_close(const sf_i2c_hw_t *hw)
{
    CHECK(hw == &sf_i2c_hw1);
}

sf_err_t sf_i2c_hw_transfer(const sf_i2c_hw_t *hw, uint32_t clock_hz, uint8_t address,
                            const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size)
{
    ++transfers;
    CHECK(hw == &sf_i2c_hw1 && clock_hz == 100000 && address == 0x59);
    CHECK(tx && tx_size && tx[0] < sizeof(regs));
    if (rx_size) {
        CHECK(tx_size == 1 && rx_size == 1);
        *rx = regs[tx[0]];
    } else {
        CHECK(tx_size == 2 && (tx[0] == DIR || tx[0] == OUT || tx[0] == MODE));
        regs[tx[0]] = tx[1];
    }
    return SF_OK;
}

struct sf_timer_controller {
    unsigned number;
};
const sf_timer_controller_t sf_gptim2 = {2};

static struct sf_timer {
    bool busy, started;
    uint32_t duty;
} timer;
static bool fail_start, fail_close;

sf_err_t sf_timer_open(const sf_timer_controller_t *controller, const sf_timer_config_t *config,
                       sf_timer_handle_t *out)
{
    CHECK(controller == &sf_gptim2 && config->tick_hz == 48000000 && config->period_ticks == 480);
    CHECK(!config->one_shot && !config->on_update);
    if (timer.busy) {
        return SF_ERR_BUSY;
    }
    timer.busy = true;
    timer.duty = 480;
    *out = &timer;
    return SF_OK;
}

sf_err_t sf_pwm_set(sf_timer_handle_t handle, unsigned channel, uint32_t high_ticks)
{
    CHECK(handle == &timer && timer.busy && channel == 2 && high_ticks <= 480);
    timer.duty = high_ticks;
    return SF_OK;
}

sf_err_t sf_timer_start(sf_timer_handle_t handle)
{
    CHECK(handle == &timer && timer.busy && !timer.duty);
    timer.started = !fail_start;
    return fail_start ? SF_ERR_BUSY : SF_OK;
}

sf_err_t sf_timer_close(sf_timer_handle_t handle)
{
    CHECK(handle == &timer && timer.busy);
    if (fail_close) {
        return SF_ERR_BUSY;
    }
    timer = (struct sf_timer){0};
    return SF_OK;
}

static uint32_t pad_value(sf_pad_t pad)
{
    sf_pin_state_t saved;
    CHECK(sf_pin_save(pad, &saved) == SF_OK);
    return saved.value;
}

int main(void)
{
    sf_i2c_bus_handle_t bus;
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    CHECK(sf_i2c_open(&sf_i2c1, &config, &bus) == SF_OK);
    sf32lb57_lcd_display_pins_t pins = {0}, other = {0};
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 100) == SF_ERR_INVALID_STATE);
    timer.busy = true;
    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_ERR_BUSY && !transfers);
    timer.busy = false;
    fail_start = true;
    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_ERR_BUSY && !transfers && !timer.busy);
    fail_start = false;
    regs[ID] = 0;
    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_ERR_IO && !timer.busy);
    regs[ID] = 0x23;
    CHECK(sf32lb57_lcd_display_pins_open(&other, bus) == SF_OK);
    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_ERR_BUSY && !timer.busy);
    CHECK(sf32lb57_lcd_display_pins_close(&other) == SF_OK);

    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_OK && timer.started && !timer.duty);
    CHECK(sf32lb57_lcd_dpi_pins_open(&pins, bus) == SF_ERR_INVALID_STATE);
    CHECK(sf32lb57_lcd_display_pins_open(&other, bus) == SF_ERR_BUSY);
    CHECK(regs[OUT] == 0x7f && regs[DIR] == 0x7f && regs[MODE] == 0x80);
    CHECK(pad_value(SF_PA11) == 60);
    CHECK(pad_value(SF_PA48) == (0x2000 | 121));
    CHECK(pad_value(SF_PA49) == 122 && pad_value(SF_PA51) == 123 && pad_value(SF_PA50) == 124);
    const sf_pad_t rgb[] = {24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 37, 38,
                            39, 40, 41, 42, 43, 44, 45, 52, 53, 54, 46, 47};
    for (size_t i = 0; i < sizeof(rgb) / sizeof(rgb[0]); ++i) {
        CHECK(pad_value(rgb[i]) == 127 + i);
    }
    CHECK(sf32lb57_lcd_display_reset(&pins, false) == SF_OK && regs[OUT] == 0xff);
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 1) == SF_OK && timer.duty == 5);
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 50) == SF_OK && timer.duty == 240);
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 100) == SF_OK && timer.duty == 480);
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 101) == SF_ERR_INVALID_ARG && timer.duty == 480);
    CHECK(sf32lb57_lcd_dpi_backlight(&pins, 0) == SF_OK && !timer.duty);
    fail_close = true;
    CHECK(sf32lb57_lcd_display_pins_close(&pins) == SF_ERR_BUSY);
    CHECK(timer.busy && pad_value(SF_PA11) == 60);
    fail_close = false;
    CHECK(sf32lb57_lcd_display_pins_close(&pins) == SF_OK && !timer.busy);
    CHECK(regs[OUT] == 0xff && regs[DIR] == 0xff && !regs[MODE]);
    for (sf_pad_t pad = SF_PA00; pad <= SF_PA57; ++pad) {
        CHECK(!pad_value(pad));
    }
    CHECK(sf_i2c_close(bus) == SF_OK);
    return 0;
}
