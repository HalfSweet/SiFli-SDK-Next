#include "components/boards/sf32lb57-lcd/spi.h"
#include "components/clock/gate.h"
#include "components/pinmux/pad.h"
#include "ll_gpio_ex.h"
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

enum { CS29 = 1u << 29, CS30 = 1u << 30 };

ll_gpio_bank_t fake_gpio;
static uint32_t pads[SF_PA57 + 1], original[SF_PA57 + 1];
static sf_pad_t fail_save, fail_config, fail_restore;

void sf_clock_enable(sf_gate_t gate)
{
    fake_gpio.clock = gate == SF_GATE_GPIO1;
}

sf_err_t sf_pin_hw_save(sf_pad_t pad, sf_pin_state_t *out)
{
    if (pad == fail_save) {
        return SF_ERR_IO;
    }
    out->value = pads[pad];
    return SF_OK;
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
    if (pad == SF_PA29 || pad == SF_PA30) {
        CHECK(fake_gpio.enabled & fake_gpio.high & (1u << pad));
    } else if (pad == SF_PA28) {
        CHECK((pads[SF_PA24] & 0x7ff) == 27 && (pads[SF_PA25] & 0x7ff) == (0x400 | 26));
    }
    /* Fail after the write to exercise rollback of the current pad as well. */
    pads[pad] = pin_update(pads[pad], route, cfg, 0xff, 8, false);
    return pad == fail_config ? SF_ERR_IO : SF_OK;
}

static void test_rollback(void)
{
    const sf_pad_t wired[] = {SF_PA24, SF_PA25, SF_PA28, SF_PA29, SF_PA30};
    sf32lb57_lcd_spi_pins_t pins = {0};
    sf32lb57_lcd_spi_cs_t state = {0};
    sf_spi_cs_t cs = {0};
    for (unsigned i = 0; i < sizeof(wired) / sizeof(wired[0]); ++i) {
        for (unsigned step = 0; step < 2; ++step) {
            fail_save = step ? wired[i] : 0;
            fail_config = step ? 0 : wired[i];
            if (wired[i] == SF_PA29 || wired[i] == SF_PA30) {
                CHECK(sf32lb57_lcd_spi_cs_open(&state, wired[i], &cs) == SF_ERR_IO);
            } else {
                CHECK(sf32lb57_lcd_spi_pins_open(&pins) == SF_ERR_IO);
            }
            CHECK(!pins.count && !state.line && !cs.set);
            CHECK(!fake_gpio.enabled && !fake_gpio.high);
            CHECK(!memcmp(pads, original, sizeof(pads)));
        }
    }
    fail_config = fail_save = 0;
}

int main(void)
{
    for (unsigned i = 0; i <= SF_PA57; ++i) {
        original[i] = pads[i] = 0x1100 + i;
    }
    test_rollback();

    sf32lb57_lcd_spi_pins_t pins = {0};
    sf32lb57_lcd_spi_cs_t a = {0}, b = {0};
    sf_spi_cs_t one = {0}, two = {0};
    CHECK(sf32lb57_lcd_spi_cs_open(&a, SF_PA24, &one) == SF_ERR_INVALID_ARG);
    fake_gpio.irq = CS29;
    CHECK(sf32lb57_lcd_spi_cs_open(&a, SF_PA29, &one) == SF_ERR_BUSY);
    fake_gpio.irq = 0;
    fake_gpio.mode = CS29;
    CHECK(sf32lb57_lcd_spi_cs_open(&a, SF_PA29, &one) == SF_ERR_BUSY);
    fake_gpio.mode = 0;
    fake_gpio.high = CS30;
    CHECK(sf32lb57_lcd_spi_cs_open(&a, SF_PA29, &one) == SF_OK);
    CHECK(sf32lb57_lcd_spi_cs_open(&a, SF_PA30, &two) == SF_ERR_INVALID_STATE);
    CHECK(sf32lb57_lcd_spi_cs_open(&b, SF_PA29, &two) == SF_ERR_BUSY);
    CHECK(sf32lb57_lcd_spi_cs_open(&b, SF_PA30, &two) == SF_OK);
    CHECK(sf32lb57_lcd_spi_pins_open(&pins) == SF_OK);
    CHECK(sf32lb57_lcd_spi_pins_open(&pins) == SF_ERR_INVALID_STATE);
    CHECK((pads[SF_PA28] & 0x7ff) == 24);
    CHECK((pads[SF_PA29] & 0x7ff) == 0x300 && (pads[SF_PA30] & 0x7ff) == 0x300);
    one.set(one.context, true);
    CHECK(fake_gpio.high == CS30);
    one.set(one.context, false);
    two.set(two.context, true);
    CHECK(fake_gpio.high == CS29);
    two.set(two.context, false);
    CHECK(fake_gpio.high == (CS29 | CS30));

    fail_restore = SF_PA24;
    CHECK(sf32lb57_lcd_spi_pins_close(&pins) == SF_ERR_IO);
    CHECK(pads[SF_PA28] == original[SF_PA28] && pads[SF_PA24] != original[SF_PA24]);
    fail_restore = 0;
    CHECK(sf32lb57_lcd_spi_pins_close(&pins) == SF_OK);
    fail_restore = SF_PA29;
    CHECK(sf32lb57_lcd_spi_cs_close(&a) == SF_ERR_IO);
    fail_restore = 0;
    CHECK(sf32lb57_lcd_spi_cs_close(&a) == SF_OK);
    CHECK(sf32lb57_lcd_spi_cs_close(&b) == SF_OK);
    CHECK(!fake_gpio.enabled && fake_gpio.high == CS30);
    CHECK(!memcmp(pads, original, sizeof(pads)));
    return 0;
}
