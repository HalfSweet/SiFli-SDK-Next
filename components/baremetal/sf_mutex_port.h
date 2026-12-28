#ifndef SF_BAREMETAL_MUTEX_PORT_H
#define SF_BAREMETAL_MUTEX_PORT_H

typedef struct {
    bool held;
} sf_mutex_port_t;

static inline bool sf_mutex_port_take(sf_mutex_port_t *port, uint32_t wait_ms)
{
    (void)wait_ms;
    if (port->held) {
        return false;
    }
    port->held = true;
    return true;
}

static inline void sf_mutex_port_give(sf_mutex_port_t *port)
{
    port->held = false;
}

static inline void sf_mutex_port_deinit(sf_mutex_port_t *port)
{
    (void)port;
}

#endif
