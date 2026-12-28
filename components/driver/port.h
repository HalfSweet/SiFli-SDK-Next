#ifndef SF_DRIVER_PORT_H
#define SF_DRIVER_PORT_H

#include "components/driver/error.h"
#include "components/runtime/mutex.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Embed once per physical controller, in zero-initialized static storage.
 * A single owner claims before publishing and releases after all users stop.
 * Only I/O operations are concurrent. Never expose the port in application APIs. */
typedef struct {
    sf_mutex_t mutex;
    uint8_t number;
} sf_driver_port_t;

sf_err_t sf_driver_port_claim(sf_driver_port_t *port, uint8_t number);
void sf_driver_port_release(sf_driver_port_t *port);

sf_err_t sf_driver_port_lock(sf_driver_port_t *port, uint32_t wait_ms);
void sf_driver_port_unlock(sf_driver_port_t *port);

#ifdef __cplusplus
}
#endif

#endif
