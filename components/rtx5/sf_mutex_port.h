#ifndef SF_RTX5_MUTEX_PORT_H
#define SF_RTX5_MUTEX_PORT_H

#include "rtx_os.h"

typedef struct {
    osRtxMutex_t storage;
    osMutexId_t handle;
    bool boot_held;
} sf_mutex_port_t;

static inline bool sf_mutex_port_take(sf_mutex_port_t *port, uint32_t wait_ms)
{
    osKernelState_t state = osKernelGetState();
    if (state == osKernelInactive || state == osKernelReady) {
        if (port->boot_held) {
            return false;
        }
        port->boot_held = true;
        return true;
    }
    if (state != osKernelRunning || osKernelLock() != 0) {
        return false;
    }
    /* osMutexNew requires a live kernel with interrupts unmasked. Only
     * creation needs serialization, the transfer runs with scheduling on. */
    if (!port->handle) {
        const osMutexAttr_t attr = {NULL, osMutexPrioInherit, &port->storage,
                                    sizeof(port->storage)};
        port->handle = osMutexNew(&attr);
    }
    osKernelUnlock();
    /* The RTX adapter uses a 1 kHz tick. */
    return port->handle && osMutexAcquire(port->handle, wait_ms) == osOK;
}

static inline void sf_mutex_port_give(sf_mutex_port_t *port)
{
    if (port->handle) {
        osMutexRelease(port->handle);
    } else {
        port->boot_held = false;
    }
}

static inline void sf_mutex_port_deinit(sf_mutex_port_t *port)
{
    if (port->handle) {
        osMutexDelete(port->handle);
    }
}

#endif
