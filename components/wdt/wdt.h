#ifndef SF_WDT_H
#define SF_WDT_H
#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_wdt_controller sf_wdt_controller_t;
extern const sf_wdt_controller_t sf_wdt_hcpu;
typedef struct sf_wdt *sf_wdt_handle_t;

typedef struct {
    uint32_t timeout_ticks; /* 1..0xffffff ticks of the watchdog clock. */
} sf_wdt_config_t;

/* SF32LB52 uses WDT1. SF32LB57 uses IWDT and expiry resets the entire chip.
 * Open reserves a writable unit without starting it. NVIC_SystemReset does not
 * stop IWDT, so open first stops a unit that still runs from before a reset.
 * The owner starts it explicitly, then feeds it before each deadline.
 * On a synchronization timeout keep the handle and assume the watchdog may
 * still be running. Only a successful close confirms that it is stopped. */
sf_err_t sf_wdt_open(const sf_wdt_controller_t *controller, const sf_wdt_config_t *config,
                     sf_wdt_handle_t *out);
sf_err_t sf_wdt_start(sf_wdt_handle_t watchdog);
sf_err_t sf_wdt_feed(sf_wdt_handle_t watchdog);
sf_err_t sf_wdt_close(sf_wdt_handle_t watchdog);

#ifdef __cplusplus
}
#endif
#endif
