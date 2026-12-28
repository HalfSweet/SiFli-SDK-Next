#ifndef SF_PINMUX_H
#define SF_PINMUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "components/driver/error.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned sf_pad_t;

/* Copy the generated values by value. The representation is private to this
 * target and SDK revision. Never construct a signal from serialized bytes. */
typedef struct {
    uint8_t first, second, fsel, pinr_byte;
} sf_signal_t;

enum { SF_PIN_GROUP = 254, SF_PIN_ANY_PA = 255 };
static const uint32_t SF_PIN_INVALID = UINT32_MAX;
static const uint32_t SF_PIN_UNCHANGED = UINT32_MAX - 1u;
static const sf_signal_t SF_SIGNAL_KEEP = {0, 0, 0, 0};

#if SF_PINMUX_TARGET / 100 == 52
#include "components/pinmux/generated/sf52.h"
#elif SF_PINMUX_TARGET / 100 == 56
#include "components/pinmux/generated/sf56.h"
#elif SF_PINMUX_TARGET / 100 == 57
#include "components/pinmux/generated/sf57.h"
#elif SF_PINMUX_TARGET / 100 == 58
#include "components/pinmux/generated/sf58.h"
#else
#error "pinmux requires a supported part number"
#endif

typedef enum { SF_PULL_KEEP, SF_PULL_NONE, SF_PULL_DOWN, SF_PULL_UP } sf_pin_pull_t;
typedef enum { SF_INPUT_KEEP, SF_INPUT_DISABLE, SF_INPUT_ENABLE } sf_pin_input_t;
typedef enum {
    SF_DRIVE_KEEP,
    SF_DRIVE_0,
    SF_DRIVE_1,
    SF_DRIVE_2,
    SF_DRIVE_3,
} sf_pin_drive_t;
typedef enum { SF_SLEW_KEEP, SF_SLEW_SLOW, SF_SLEW_FAST } sf_pin_slew_t;
typedef enum { SF_SCHMITT_KEEP, SF_SCHMITT_DISABLE, SF_SCHMITT_ENABLE } sf_pin_schmitt_t;

/* Zero-initialized fields preserve the current setting. */
typedef struct {
    sf_signal_t signal;
    sf_pin_pull_t pull;
    sf_pin_input_t input;
    sf_pin_drive_t drive;
    sf_pin_slew_t slew;
    sf_pin_schmitt_t schmitt;
} sf_pin_config_t;

/* A snapshot belongs to one pad. Peripheral-wide PINR fields are shared and
 * are deliberately excluded. Reconnect a moved signal explicitly. */
typedef struct {
    uint32_t value;
    sf_pad_t pad;
    uint32_t wake;
} sf_pin_state_t;

sf_err_t sf_pin_save(sf_pad_t pad, sf_pin_state_t *out);
sf_err_t sf_pin_restore(sf_pad_t pad, const sf_pin_state_t *saved);

/* Private boundary. Keep large runtime decisions out of each call site. */
uint32_t sf_pin_group_runtime(sf_pad_t pad, unsigned group);
sf_err_t sf_pin_commit(sf_pad_t pad, uint32_t code, const sf_pin_config_t *cfg);
extern void sf_pin_invalid_route(void)
    __attribute__((error("pinmux: signal is unavailable on this pad or part")));

static inline __attribute__((always_inline)) uint32_t sf_pin_decode(sf_pad_t pad,
                                                                    sf_signal_t signal)
{
    if (signal.first == SF_PIN_GROUP) {
        return __builtin_constant_p(signal.second) ? sf_pin_group(pad, signal.second)
                                                   : sf_pin_group_runtime(pad, signal.second);
    }
    if (signal.first == SF_PIN_ANY_PA) {
        if (pad > signal.second) {
            return SF_PIN_INVALID;
        }
#if SF_PINMUX_TARGET / 100 == 52
        if (signal.pinr_byte) {
            /* SF52 PINR uses a six-bit field at each byte boundary. Decode
             * the aligned word and bit position for one 32-bit update. */
            unsigned offset = signal.pinr_byte & ~3u;
            unsigned shift = (signal.pinr_byte & 3u) * 8u;
            return signal.fsel | (offset << 8) | (shift << 16) | (6u << 24);
        }
#endif
        return signal.fsel;
    }
    if (!(signal.first | signal.second | signal.fsel | signal.pinr_byte)) {
        return SF_PIN_UNCHANGED;
    }
    return (pad == signal.first || pad == signal.second) ? signal.fsel : SF_PIN_INVALID;
}

static inline __attribute__((always_inline)) sf_err_t sf_pin_apply(sf_pad_t pad, sf_signal_t signal,
                                                                   const sf_pin_config_t *cfg)
{
    uint32_t code = sf_pin_decode(pad, signal);
    bool valid = sf_pin_available(pad) && code != SF_PIN_INVALID &&
                 (cfg != NULL || code != SF_PIN_UNCHANGED);
    if (__builtin_constant_p(valid) && !valid) {
        sf_pin_invalid_route();
    }
    return valid ? sf_pin_commit(pad, code, cfg) : SF_ERR_INVALID_ARG;
}

/* Route a signal without changing any electrical characteristics. */
static inline __attribute__((always_inline)) sf_err_t sf_pin_connect(sf_pad_t pad,
                                                                     sf_signal_t signal)
{
    return sf_pin_apply(pad, signal, NULL);
}

static inline __attribute__((always_inline)) sf_err_t sf_pin_configure(sf_pad_t pad,
                                                                       const sf_pin_config_t *cfg)
{
    return cfg ? sf_pin_apply(pad, cfg->signal, cfg) : SF_ERR_INVALID_ARG;
}

sf_err_t sf_pin_set_pull(sf_pad_t pad, sf_pin_pull_t pull);
sf_err_t sf_pin_set_drive(sf_pad_t pad, sf_pin_drive_t drive);
sf_err_t sf_pin_set_input(sf_pad_t pad, sf_pin_input_t input);
sf_err_t sf_pin_set_slew(sf_pad_t pad, sf_pin_slew_t slew);
sf_err_t sf_pin_set_schmitt(sf_pad_t pad, sf_pin_schmitt_t schmitt);

#ifdef __cplusplus
}
#endif
#endif
