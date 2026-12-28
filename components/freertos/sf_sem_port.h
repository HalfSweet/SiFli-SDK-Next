#ifndef SF_FREERTOS_SEM_PORT_H
#define SF_FREERTOS_SEM_PORT_H

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "components/cmsis/cm33.h"

typedef struct {
    StaticSemaphore_t storage;
    SemaphoreHandle_t volatile handle;
    uint32_t count; /* Until the first scheduled take publishes handle. */
    uint32_t max;
} sf_sem_port_t;

static inline bool sf_sem_can_block(void)
{
    return !__get_IPSR() && !__get_PRIMASK() && !__get_BASEPRI() &&
           xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}

static inline bool sf_sem_port_take(sf_sem_port_t *port, uint32_t wait_ms)
{
    BaseType_t state = xTaskGetSchedulerState();
    if (state == taskSCHEDULER_NOT_STARTED) {
        uint32_t masked = __get_PRIMASK();
        __disable_irq();
        bool taken = port->count != 0;
        port->count -= taken;
        __set_PRIMASK(masked);
        return taken;
    }
    if (state != taskSCHEDULER_RUNNING || __get_PRIMASK() || __get_BASEPRI()) {
        return false;
    }
    /* A kernel object created before the scheduler leaves BASEPRI raised. The
     * critical section also excludes an ISR that still counts in port->count. */
    taskENTER_CRITICAL();
    if (!port->handle) {
        port->handle = xSemaphoreCreateCountingStatic(port->max, port->count, &port->storage);
    }
    taskEXIT_CRITICAL();
    return port->handle && xSemaphoreTake(port->handle, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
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
    if (!__get_IPSR()) {
        return xSemaphoreGive(port->handle) == pdTRUE;
    }
    BaseType_t woken = pdFALSE;
    bool given = xSemaphoreGiveFromISR(port->handle, &woken) == pdTRUE;
    portYIELD_FROM_ISR(woken);
    return given;
}

static inline void sf_sem_port_deinit(sf_sem_port_t *port)
{
    if (port->handle) {
        vSemaphoreDelete(port->handle);
    }
}

#endif
