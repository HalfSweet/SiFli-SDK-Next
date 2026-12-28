#ifndef SF_BTIM_H
#define SF_BTIM_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_btim_controller sf_btim_controller_t;
extern const sf_btim_controller_t sf_btim1;
extern const sf_btim_controller_t sf_btim2;
typedef struct sf_btim *sf_btim_handle_t;

typedef struct {
    uint32_t tick_hz;      /* Exact input clock divisor, prescaler 1..65536. */
    uint64_t period_ticks; /* 2..2^32, inclusive. */
    bool one_shot;
    void (*on_update)(sf_btim_handle_t timer, void *user); /* Optional, IRQ priority 5. */
    void *user;
} sf_btim_config_t;

/* Open stopped. The tick keeps its rate when HCLK changes. Serialize lifetime changes.
 * Start reloads the full period. Stop discards any pending update. */
sf_err_t sf_btim_open(const sf_btim_controller_t *controller, const sf_btim_config_t *config,
                      sf_btim_handle_t *out);
sf_err_t sf_btim_start(sf_btim_handle_t timer);
sf_err_t sf_btim_stop(sf_btim_handle_t timer);
sf_err_t sf_btim_count(sf_btim_handle_t timer, uint32_t *ticks);
/* Without a callback, consume the sticky update flag. Multiple updates coalesce. */
sf_err_t sf_btim_elapsed(sf_btim_handle_t timer, bool *elapsed);
sf_err_t sf_btim_close(sf_btim_handle_t timer);

#ifdef __cplusplus
}
#endif
#endif
