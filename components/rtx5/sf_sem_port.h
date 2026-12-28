#ifndef SF_RTX5_SEM_PORT_H
#define SF_RTX5_SEM_PORT_H

#include "rtx_os.h"
#include "components/cmsis/cm33.h"

typedef struct {
    osRtxSemaphore_t storage;
    osSemaphoreId_t volatile handle;
    volatile uint32_t count; /* Until the first scheduled take publishes handle. */
    uint32_t max;
} sf_sem_port_t;

static inline bool sf_sem_can_block(void)
{
    return !__get_IPSR() && !__get_PRIMASK() && !__get_BASEPRI() &&
           osKernelGetState() == osKernelRunning;
}

static inline bool sf_sem_port_take(sf_sem_port_t *port, uint32_t wait_ms)
{
    osKernelState_t state = osKernelGetState();
    if (state == osKernelInactive || state == osKernelReady) {
        uint32_t masked = __get_PRIMASK();
        __disable_irq();
        bool taken = port->count != 0;
        port->count -= taken;
        __set_PRIMASK(masked);
        return taken;
    }
    if (state != osKernelRunning || osKernelLock() != 0) {
        return false;
    }
    /* RTX creates objects through SVC with interrupts enabled. An ISR can give
     * in the meantime, so transfer the late counts after publishing. */
    if (!port->handle) {
        const osSemaphoreAttr_t attr = {NULL, 0, &port->storage, sizeof(port->storage)};
        uint32_t initial = port->count;
        osSemaphoreId_t handle = osSemaphoreNew(port->max, initial, &attr);
        if (handle) {
            __disable_irq();
            uint32_t late = port->count - initial;
            port->handle = handle;
            __enable_irq();
            while (late--) {
                osSemaphoreRelease(handle);
            }
        }
    }
    osKernelUnlock();
    /* The RTX adapter uses a 1 kHz tick. */
    return port->handle && osSemaphoreAcquire(port->handle, wait_ms) == osOK;
}

static inline bool sf_sem_port_give(sf_sem_port_t *port)
{
    if (!port->handle) {
        uint32_t masked = __get_PRIMASK();
        __disable_irq();
        bool boot = !port->handle;
        bool given = boot && port->count < port->max;
        port->count += given;
        __set_PRIMASK(masked);
        if (boot) {
            return given;
        }
    }
    return osSemaphoreRelease(port->handle) == osOK;
}

static inline void sf_sem_port_deinit(sf_sem_port_t *port)
{
    if (port->handle) {
        osSemaphoreDelete(port->handle);
    }
}

#endif
