#include "components/boards/sf32lb57-lcd/spi.h"

#include "ll_gpio_ex.h"
#include "components/clock/gate.h"

/* Connect the clock last and disconnect it first. */
static const sf_pad_t bus_pads[] = {SF_PA25, SF_PA24, SF_PA28};

sf_err_t sf32lb57_lcd_spi_pins_close(sf32lb57_lcd_spi_pins_t *pins)
{
    if (!pins) {
        return SF_ERR_INVALID_ARG;
    }
    while (pins->count) {
        unsigned i = pins->count - 1;
        sf_err_t status = sf_pin_restore(bus_pads[i], &pins->saved[i]);
        if (status != SF_OK) {
            return status;
        }
        --pins->count;
    }
    return SF_OK;
}

sf_err_t sf32lb57_lcd_spi_pins_open(sf32lb57_lcd_spi_pins_t *pins)
{
    if (!pins) {
        return SF_ERR_INVALID_ARG;
    }
    if (pins->count) {
        return SF_ERR_INVALID_STATE;
    }
    for (unsigned i = 0; i < sizeof(bus_pads) / sizeof(bus_pads[0]); ++i) {
        sf_err_t status = sf_pin_save(bus_pads[i], &pins->saved[i]);
        if (status != SF_OK) {
            return status;
        }
    }
    pins->count = sizeof(bus_pads) / sizeof(bus_pads[0]);

    /* These pads also support direct FSEL 1. Use the SF32LB57-LCD matrix routes. */
    static const sf_pin_config_t miso = {
        .signal = SF_SPI1_DI_MATRIX,
        .pull = SF_PULL_NONE,
        .input = SF_INPUT_ENABLE,
    };
    static const sf_pin_config_t mosi = {
        .signal = SF_SPI1_DIO_MATRIX,
        .pull = SF_PULL_NONE,
        .input = SF_INPUT_DISABLE,
    };
    static const sf_pin_config_t sclk = {
        .signal = SF_SPI1_CLK_MATRIX,
        .pull = SF_PULL_NONE,
        .input = SF_INPUT_DISABLE,
    };
    sf_err_t status = sf_pin_configure(SF_PA25, &miso);
    if (status == SF_OK) {
        status = sf_pin_configure(SF_PA24, &mosi);
    }
    if (status == SF_OK) {
        status = sf_pin_configure(SF_PA28, &sclk);
    }
    if (status != SF_OK) {
        sf_err_t rollback = sf32lb57_lcd_spi_pins_close(pins);
        return rollback == SF_OK ? status : rollback;
    }
    return SF_OK;
}

static void set_cs(void *context, bool selected)
{
    const sf32lb57_lcd_spi_cs_t *state = context;
    if (selected) {
        ll_gpio_pa_set_low(state->line);
    } else {
        ll_gpio_pa_set_high(state->line);
    }
}

sf_err_t sf32lb57_lcd_spi_cs_close(sf32lb57_lcd_spi_cs_t *state)
{
    if (!state) {
        return SF_ERR_INVALID_ARG;
    }
    if (!state->line) {
        return SF_OK;
    }
    set_cs(state, false);
    ll_gpio_pa_disable_output(state->line);
    sf_err_t status = sf_pin_restore(state->line == 29 ? SF_PA29 : SF_PA30, &state->saved);
    if (status != SF_OK) {
        return status;
    }
    if (!state->saved_high) {
        ll_gpio_pa_set_low(state->line);
    }
    state->line = 0;
    return SF_OK;
}

sf_err_t sf32lb57_lcd_spi_cs_open(sf32lb57_lcd_spi_cs_t *state, sf_pad_t pad, sf_spi_cs_t *out)
{
    if (!state || !out || (pad != SF_PA29 && pad != SF_PA30)) {
        return SF_ERR_INVALID_ARG;
    }
    if (state->line) {
        return SF_ERR_INVALID_STATE;
    }
    const uint8_t line = pad == SF_PA29 ? 29 : 30;
    sf_clock_enable(SF_GATE_GPIO1);
    uint32_t bit;
    ll_gpio_bank_t *bank = ll_gpio_pa_resolve_bank(line, &bit);
    if (ll_gpio_bank_is_output_enabled(bank, bit) || ll_gpio_bank_is_irq_enabled(bank, bit) ||
        (ll_gpio_bank_get_output_mode(bank) & bit)) {
        return SF_ERR_BUSY;
    }
    sf_err_t status = sf_pin_save(pad, &state->saved);
    if (status != SF_OK) {
        return status;
    }
    state->line = line;
    state->saved_high = ll_gpio_pa_is_output_high(line);
    /* Preload the inactive latch before enabling output or switching the mux. */
    set_cs(state, false);
    ll_gpio_pa_enable_output(line);
    static const sf_pin_config_t cs = {
        .signal = SF_GPIO,
        .pull = SF_PULL_UP,
        .input = SF_INPUT_DISABLE,
    };
    status = sf_pin_configure(pad, &cs);
    if (status != SF_OK) {
        sf_err_t rollback = sf32lb57_lcd_spi_cs_close(state);
        return rollback == SF_OK ? status : rollback;
    }
    *out = (sf_spi_cs_t){.set = set_cs, .context = state};
    return SF_OK;
}
