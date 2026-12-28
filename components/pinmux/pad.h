#ifndef SF_PINMUX_PAD_H
#define SF_PINMUX_PAD_H

#include "components/pinmux/internal.h"

/* Electrical fields are relative to PE. On MODE pads SR and DS0 are
 * unavailable, and the single drive bit occupies the DS1 position. */
static inline bool pin_supported(const sf_pin_config_t *cfg, bool mode_pad)
{
    return !mode_pad || (cfg->slew == SF_SLEW_KEEP && cfg->drive <= SF_DRIVE_1);
}

static inline uint32_t pin_update(uint32_t value, const sf_pin_route_t *route,
                                  const sf_pin_config_t *cfg, unsigned fsel_mask, unsigned pe_shift,
                                  bool mode)
{
    enum { PE = 1, PS = 2, IE = 4, IS = 8, SR = 16 };
    unsigned mask = 0, bits = 0;
    if (route) {
        value = (value & ~fsel_mask) | route->fsel;
    }
    if (cfg->pull != SF_PULL_KEEP) {
        mask |= PE | PS;
        bits |= cfg->pull == SF_PULL_UP ? PE | PS : cfg->pull == SF_PULL_DOWN ? PE : 0;
    }
    if (cfg->input != SF_INPUT_KEEP) {
        mask |= IE;
        bits |= cfg->input == SF_INPUT_ENABLE ? IE : 0;
    }
    if (cfg->schmitt != SF_SCHMITT_KEEP) {
        mask |= IS;
        bits |= cfg->schmitt == SF_SCHMITT_ENABLE ? IS : 0;
    }
    if (cfg->slew != SF_SLEW_KEEP) {
        mask |= SR;
        bits |= cfg->slew == SF_SLEW_SLOW ? SR : 0;
    }
    if (cfg->drive != SF_DRIVE_KEEP) {
        unsigned shift = mode ? 6u : 5u;
        mask |= (mode ? 1u : 3u) << shift;
        bits |= (unsigned)(cfg->drive - SF_DRIVE_0) << shift;
    }
    return (value & ~(mask << pe_shift)) | (bits << pe_shift);
}

#endif
