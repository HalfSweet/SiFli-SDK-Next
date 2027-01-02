#ifndef SF_LPTIM_H
#define SF_LPTIM_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_lptim_controller sf_lptim_controller_t;
extern const sf_lptim_controller_t sf_lptim1;
#ifndef SF32LB58X
/* On SF32LB58x, LPTIM2 resides in LPSYS AON (0x50041000) and is not exposed to HCPU. */
extern const sf_lptim_controller_t sf_lptim2;
#endif
typedef struct sf_lptim *sf_lptim_handle_t;

typedef enum {
    SF_LPTIM_LPCLK, /* Board-selected low-frequency source. */
    SF_LPTIM_PCLK2,
} sf_lptim_clock_t;

typedef struct {
    sf_lptim_clock_t clock;
    uint16_t divider; /* Power of two, 1..128. */
    uint32_t reload;  /* Hardware auto-reload threshold, 1..0xffffff. */
    bool one_shot;
    void (*on_overflow)(sf_lptim_handle_t timer, void *user); /* Optional, IRQ priority 5. */
    void *user;
} sf_lptim_config_t;

/* Start resets the counter. The selected clock must be running. These APIs
 * configure counting and local interrupts. sf_power_light_sleep borrows LPTIM1. */
sf_err_t sf_lptim_open(const sf_lptim_controller_t *controller, const sf_lptim_config_t *config,
                       sf_lptim_handle_t *out);
sf_err_t sf_lptim_start(sf_lptim_handle_t timer);
sf_err_t sf_lptim_stop(sf_lptim_handle_t timer);
/* On LPCLK, wait for two consecutive equal samples or return SF_ERR_TIMEOUT. */
sf_err_t sf_lptim_count(sf_lptim_handle_t timer, uint32_t *ticks);
/* Without a callback, consume the sticky overflow flag. Multiple events coalesce. */
sf_err_t sf_lptim_elapsed(sf_lptim_handle_t timer, bool *elapsed);
/* Retain the handle on a counter reset timeout. Restore the clock and retry. */
sf_err_t sf_lptim_close(sf_lptim_handle_t timer);

#ifdef __cplusplus
}
#endif
#endif
