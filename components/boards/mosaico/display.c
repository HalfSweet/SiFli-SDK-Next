#include "components/boards/mosaico/display.h"
#include "components/boards/mosaico/expander.h"
#include "components/pinmux/pinmux.h"
#include "components/runtime/time.h"

/* Measured on a V1.0 board. The V1.0 schematic shows TP_SCL on PA47 and DIO0, CLK
 * and DIO2 on PA48 to PA50 instead. Only PA46 and PA50 have the I2C pull-ups.
 * DS0=1 and DS1=1 is 12 mA. Connect CLK last and disconnect it first. */
static const struct {
    sf_pad_t pad;
    sf_signal_t signal;
    sf_pin_input_t input;
    sf_pin_drive_t drive;
} routes[] = {
    {SF_PA51, SF_LCDC_SPI_CS, SF_INPUT_DISABLE, SF_DRIVE_KEEP},
    {SF_PA47, SF_LCDC_SPI_DIO0, SF_INPUT_ENABLE, SF_DRIVE_3},
    {SF_PA52, SF_LCDC_SPI_DIO1, SF_INPUT_ENABLE, SF_DRIVE_3},
    {SF_PA49, SF_LCDC_SPI_DIO2, SF_INPUT_ENABLE, SF_DRIVE_3},
    {SF_PA53, SF_LCDC_SPI_DIO3, SF_INPUT_ENABLE, SF_DRIVE_3},
    {SF_PA48, SF_LCDC_SPI_CLK, SF_INPUT_DISABLE, SF_DRIVE_3},
};
enum { ROUTES = sizeof(routes) / sizeof(routes[0]) };

static sf_pin_state_t saved[ROUTES];
static unsigned routed;
static bool powered, sleeping;
static sf_lcdc_handle_t lcd;
static sf_co5300_handle_t active;

/* Safe to repeat after a failure. Pads float before the panel loses its supply. */
static sf_err_t release(void)
{
    sf_err_t err = lcd ? sf_lcdc_close(lcd) : SF_OK;
    if (err != SF_OK) {
        return err;
    }
    lcd = NULL;
    for (; routed; --routed) {
        err = sf_pin_restore(routes[routed - 1].pad, &saved[routed - 1]);
        if (err != SF_OK) {
            return err;
        }
    }
    if (powered) {
        err = sf_mosaico_expander_set(SF_MOSAICO_PANEL_RUN, false);
        if (err == SF_OK) {
            err = sf_mosaico_expander_set(SF_MOSAICO_PANEL_ON | SF_MOSAICO_PANEL_VCI, false);
        }
        powered = err != SF_OK;
    }
    return err;
}

static sf_err_t route(void)
{
    for (unsigned i = 0; i < ROUTES; ++i) {
        sf_err_t err = sf_pin_save(routes[i].pad, &saved[i]);
        if (err != SF_OK) {
            return err;
        }
        const sf_pin_config_t config = {
            .signal = routes[i].signal,
            .pull = SF_PULL_NONE,
            .input = routes[i].input,
            .drive = routes[i].drive,
        };
        ++routed;
        err = sf_pin_configure(routes[i].pad, &config);
        if (err != SF_OK) {
            return err;
        }
    }
    return SF_OK;
}

static sf_err_t set(uint16_t outputs, bool high, uint32_t wait_ms)
{
    sf_err_t err = sf_mosaico_expander_set(outputs, high);
    sf_sleep_ms(wait_ms);
    return err;
}

/* Connect the pads to a powered panel in reset, then give it a complete pulse.
 * It accepts commands 120 ms later. */
static sf_err_t start_panel(sf_i2c_bus_handle_t bus)
{
    sf_err_t err = sf_mosaico_expander_open(bus);
    powered = err == SF_OK;
    if (err == SF_OK) {
        err = set(SF_MOSAICO_PANEL_RUN, false, 0);
    }
    if (err == SF_OK) {
        err = set(SF_MOSAICO_PANEL_ON | SF_MOSAICO_PANEL_VCI, true, 21);
    }
    if (err == SF_OK) {
        err = route();
    }
    if (err == SF_OK) {
        err = set(SF_MOSAICO_PANEL_RUN, true, 6);
    }
    if (err == SF_OK) {
        err = set(SF_MOSAICO_PANEL_RUN, false, 11);
    }
    return err == SF_OK ? set(SF_MOSAICO_PANEL_RUN, true, 121) : err;
}

sf_err_t sf_mosaico_display_open(sf_i2c_bus_handle_t bus, sf_co5300_handle_t *out)
{
    if (!bus || !out) {
        return SF_ERR_INVALID_ARG;
    }
    if (active) {
        return SF_ERR_BUSY;
    }
    /* Finish a previously interrupted rollback before claiming anything. */
    sf_err_t err = release();
    if (err != SF_OK) {
        return err;
    }
    const sf_lcdc_config_t config = {.clock_hz = 48000000, .read_hz = 2000000};
    err = sf_lcdc_open(&sf_lcdc1, &config, &lcd);
    if (err != SF_OK) {
        return err;
    }
    err = start_panel(bus);
    if (err == SF_OK) {
        err = sf_co5300_open(lcd, &sf_co5300_h0214f002, &active);
    }
    if (err != SF_OK) {
        sf_err_t cleanup = release();
        return cleanup == SF_OK ? err : cleanup;
    }
    sleeping = false;
    *out = active;
    return SF_OK;
}

sf_err_t sf_mosaico_display_close(sf_co5300_handle_t panel)
{
    if (!panel || panel != active) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sleeping) {
        sf_err_t err = sf_co5300_close(panel);
        if (err != SF_OK) {
            return err;
        }
        sleeping = true;
    }
    sf_err_t err = release();
    if (err == SF_OK) {
        active = NULL;
    }
    return err;
}
