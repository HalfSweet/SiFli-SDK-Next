#ifndef SF_BAREMETAL_SEM_PORT_H
#define SF_BAREMETAL_SEM_PORT_H

#include "components/cmsis/cm33.h"
#include "components/delay/delay.h"

typedef struct {
    volatile uint32_t count;
    uint32_t max;
} sf_sem_port_t;

static inline bool sf_sem_can_block(void)
{
    return false;
}

static inline bool sf_sem_available(void *context)
{
    return ((sf_sem_port_t *)context)->count != 0;
}

static inline bool sf_sem_port_take(sf_sem_port_t *port, uint32_t wait_ms)
{
    if (!sf_poll_until(sf_sem_available, port, wait_ms)) {
        return false;
    }
    /* Only this context consumes. An ISR can only raise the count. */
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    --port->count;
    __set_PRIMASK(masked);
    return true;
}

static inline bool sf_sem_port_give(sf_sem_port_t *port)
{
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    bool given = port->count < port->max;
    port->count += given;
    __set_PRIMASK(masked);
    return given;
}

static inline void sf_sem_port_deinit(sf_sem_port_t *port)
{
    (void)port;
}

#endif
