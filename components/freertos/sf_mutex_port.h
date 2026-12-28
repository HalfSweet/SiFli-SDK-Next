#ifndef SF_FREERTOS_MUTEX_PORT_H
#define SF_FREERTOS_MUTEX_PORT_H

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "components/cmsis/cm33.h"

typedef struct {
    StaticSemaphore_t storage;
    SemaphoreHandle_t handle;
    bool boot_held;
} sf_mutex_port_t;

static inline bool sf_mutex_port_take(sf_mutex_port_t *port, uint32_t wait_ms)
{
    BaseType_t state = xTaskGetSchedulerState();
    if (state == taskSCHEDULER_NOT_STARTED) {
        if (port->boot_held) {
            return false;
        }
        port->boot_held = true;
        return true;
    }
    if (state != taskSCHEDULER_RUNNING || __get_PRIMASK() || __get_BASEPRI()) {
        return false;
    }
    /* The BSP probes devices before any task exists. Publish the static
     * kernel object once on first scheduled use, never wait while masked. */
    taskENTER_CRITICAL();
    if (!port->handle) {
        port->handle = xSemaphoreCreateMutexStatic(&port->storage);
    }
    taskEXIT_CRITICAL();
    return port->handle && xSemaphoreTake(port->handle, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}

static inline void sf_mutex_port_give(sf_mutex_port_t *port)
{
    if (port->handle) {
        xSemaphoreGive(port->handle);
    } else {
        port->boot_held = false;
    }
}

static inline void sf_mutex_port_deinit(sf_mutex_port_t *port)
{
    if (port->handle) {
        vSemaphoreDelete(port->handle);
    }
}

#endif
