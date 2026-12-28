#include "components/pinmux/internal.h"

uint32_t sf_pin_group_runtime(sf_pad_t pad, unsigned group)
{
    return sf_pin_group(pad, group);
}

sf_err_t sf_pin_commit(sf_pad_t pad, uint32_t code, const sf_pin_config_t *cfg)
{
    static const sf_pin_config_t keep = {0};
    if (!cfg) {
        cfg = &keep;
    }
    if ((unsigned)cfg->pull > SF_PULL_UP || (unsigned)cfg->input > SF_INPUT_ENABLE ||
        (unsigned)cfg->drive > SF_DRIVE_3 || (unsigned)cfg->slew > SF_SLEW_FAST ||
        (unsigned)cfg->schmitt > SF_SCHMITT_ENABLE) {
        return SF_ERR_INVALID_ARG;
    }
    sf_pin_route_t route = {
        .fsel = (uint8_t)code,
        .pinr = (uint8_t)(code >> 8),
        .shift = (uint8_t)(code >> 16),
        .width = (uint8_t)(code >> 24),
    };
    return sf_pin_hw_apply(pad, code == SF_PIN_UNCHANGED ? NULL : &route, cfg);
}

sf_err_t sf_pin_save(sf_pad_t pad, sf_pin_state_t *out)
{
    if (!out || !sf_pin_available(pad)) {
        return SF_ERR_INVALID_ARG;
    }
    out->pad = pad;
    return sf_pin_hw_save(pad, out);
}

sf_err_t sf_pin_restore(sf_pad_t pad, const sf_pin_state_t *saved)
{
    if (!saved || pad != saved->pad || !sf_pin_available(pad)) {
        return SF_ERR_INVALID_ARG;
    }
    return sf_pin_hw_restore(pad, saved);
}

sf_err_t sf_pin_set_pull(sf_pad_t pad, sf_pin_pull_t pull)
{
    return sf_pin_configure(pad, &(sf_pin_config_t){.pull = pull});
}

sf_err_t sf_pin_set_drive(sf_pad_t pad, sf_pin_drive_t drive)
{
    return sf_pin_configure(pad, &(sf_pin_config_t){.drive = drive});
}

sf_err_t sf_pin_set_input(sf_pad_t pad, sf_pin_input_t input)
{
    return sf_pin_configure(pad, &(sf_pin_config_t){.input = input});
}

sf_err_t sf_pin_set_slew(sf_pad_t pad, sf_pin_slew_t slew)
{
    return sf_pin_configure(pad, &(sf_pin_config_t){.slew = slew});
}

sf_err_t sf_pin_set_schmitt(sf_pad_t pad, sf_pin_schmitt_t schmitt)
{
    return sf_pin_configure(pad, &(sf_pin_config_t){.schmitt = schmitt});
}
