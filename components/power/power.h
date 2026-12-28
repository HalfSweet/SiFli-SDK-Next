#ifndef SF_POWER_H
#define SF_POWER_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SF_POWER_WAKE_TIMER = 1u << 0, /* The timeout. Always armed. */
    SF_POWER_WAKE_RTC = 1u << 1,   /* An alarm armed with sf_rtc_set_alarm. */
    SF_POWER_WAKE_GPIO = 1u << 2,  /* Any line armed with sf_gpio_watch. */
};

typedef struct {
    uint32_t lpclk_hz;   /* Measured rate of the running LPCLK, 256..65535. */
    uint32_t timeout_ms; /* 20..60000. Bounds every sleep, even with other sources. */
    uint32_t sources;    /* SF_POWER_WAKE_RTC | SF_POWER_WAKE_GPIO, or 0. */
} sf_power_sleep_config_t;

typedef struct {
    uint32_t sources;    /* SF_POWER_WAKE_* flags seen at wakeup. */
    uint32_t elapsed_ms; /* Time asleep, also credited to the RTOS tick. */
} sf_power_wake_t;

/* Stop the HCPU clocks until a wake source fires. docs/power.md lists what is
 * tested on hardware. Task context with interrupts enabled, the scheduler running and
 * the stack in SRAM. Borrows LPTIM1. Pending callbacks run before the call returns.
 * SF_ERR_BUSY means a hold, a pending interrupt or an LPTIM1 owner kept the
 * HCPU awake. The clocks and *out are then unchanged. */
sf_err_t sf_power_light_sleep(const sf_power_sleep_config_t *config, sf_power_wake_t *out);

#ifdef __cplusplus
}
#endif
#endif
