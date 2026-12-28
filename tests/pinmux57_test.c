#include "components/pinmux/pinmux.h"
#include <stdio.h>
#include <stdlib.h>

static void check(bool success, unsigned line)
{
    if (!success) {
        fprintf(stderr, "pinmux check failed at line %u\n", line);
        exit(1);
    }
}

#define CHECK(test) check((test), __LINE__)

static uint32_t value(sf_pad_t pad)
{
    sf_pin_state_t state;
    CHECK(sf_pin_save(pad, &state) == SF_OK);
    return state.value;
}

int main(void)
{
    /* The 57 has a dedicated SPI clock on PA28 and a matrix fallback. */
    CHECK(sf_pin_connect(SF_PA28, SF_SPI1_CLK) == SF_OK);
    CHECK(value(SF_PA28) == 1);
    CHECK(sf_pin_connect(SF_PA28, SF_SPI1_CLK_MATRIX) == SF_OK);
    CHECK(value(SF_PA28) == 24);
    CHECK(sf_pin_connect(SF_PA22, SF_SPI1_CLK) == SF_OK);
    CHECK(value(SF_PA22) == 24);
    CHECK(sf_pin_connect(SF_SA02, SF_MPI1_DIO1) == SF_OK);
    CHECK(value(SF_SA02) == 1);
    CHECK(sf_pin_connect(SF_SA02, SF_MPI1_DIO1_FSEL4) == SF_OK);
    CHECK(value(SF_SA02) == 4);

    CHECK(sf_pin_set_pull(SF_PA22, SF_PULL_UP) == SF_OK);
    CHECK(sf_pin_set_drive(SF_PA22, SF_DRIVE_3) == SF_OK);
    CHECK(sf_pin_set_schmitt(SF_PA22, SF_SCHMITT_ENABLE) == SF_OK);
    CHECK(sf_pin_set_slew(SF_PA22, SF_SLEW_SLOW) == SF_OK);
    CHECK(sf_pin_set_input(SF_PA22, SF_INPUT_ENABLE) == SF_OK);
    CHECK(value(SF_PA22) == 0x7f18);
    sf_pin_state_t saved;
    CHECK(sf_pin_save(SF_PA22, &saved) == SF_OK);
    CHECK(sf_pin_connect(SF_PA22, SF_I2C1_SCL) == SF_OK);
    CHECK(value(SF_PA22) == 0x7f10);
    const sf_pin_config_t settings = {
        .pull = SF_PULL_DOWN,
        .drive = SF_DRIVE_0,
        .input = SF_INPUT_DISABLE,
        .slew = SF_SLEW_FAST,
        .schmitt = SF_SCHMITT_DISABLE,
    };
    CHECK(sf_pin_configure(SF_PA22, &settings) == SF_OK);
    CHECK(value(SF_PA22) == 0x110);
    CHECK(sf_pin_restore(SF_PA28, &saved) == SF_ERR_INVALID_ARG);
    CHECK(value(SF_PA28) == 24);
    CHECK(sf_pin_restore(SF_PA22, &saved) == SF_OK);
    CHECK(value(SF_PA22) == 0x7f18);

    CHECK(sf_pin_configure(SF_PA22, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_pin_save(SF_PA22, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_pin_restore(SF_PA22, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_pin_connect(SF_PA51, SF_LCDC_DPI_VSYNC) == SF_OK);
    CHECK(value(SF_PA51) == 123);
    CHECK(sf_pin_available(SF_PA57));
    CHECK(!sf_pin_available(SF_PB00));
    CHECK(sf_pin_save(SF_PB00, &saved) == SF_ERR_INVALID_ARG);
    CHECK(sf_pin_set_pull(SF_PA22, (sf_pin_pull_t)-1) == SF_ERR_INVALID_ARG);
    CHECK(sf_pin_set_drive(SF_PA22, (sf_pin_drive_t)5) == SF_ERR_INVALID_ARG);
    volatile sf_signal_t dynamic = SF_SIGNAL_KEEP;
    CHECK(sf_pin_connect(SF_PA22, dynamic) == SF_ERR_INVALID_ARG);
    dynamic = SF_MPI1_CLK;
    CHECK(sf_pin_connect(SF_PA22, dynamic) == SF_ERR_INVALID_ARG);
    CHECK(value(SF_PA22) == 0x7f18);
    dynamic = SF_SPI1_CLK;
    CHECK(sf_pin_connect(SF_PA22, dynamic) == SF_OK);
    CHECK(value(SF_PA22) == 0x7f18);
    return 0;
}
