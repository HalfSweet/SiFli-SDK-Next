#ifndef SF_FREERTOS_CONFIG_H
#define SF_FREERTOS_CONFIG_H

#include "components/clock/clock.h"

#define configCPU_CLOCK_HZ                   sf_clock_get_hz(SF_CLOCK_HCLK)
#define configTICK_RATE_HZ                   1000u
#define configTICK_TYPE_WIDTH_IN_BITS        TICK_TYPE_WIDTH_32_BITS
#define configMAX_PRIORITIES                 4
#define configMINIMAL_STACK_SIZE             192
#define configMAX_SYSCALL_INTERRUPT_PRIORITY 0x80u
#define configUSE_PREEMPTION                 1
#define configUSE_IDLE_HOOK                  1
#define configUSE_TICK_HOOK                  0
#define configUSE_PICOLIBC_TLS               1
#define configUSE_TIMERS                     0
#define configUSE_COUNTING_SEMAPHORES        1
#define configUSE_MUTEXES                    1
#define INCLUDE_xTaskGetSchedulerState       1
#define INCLUDE_xTaskGetCurrentTaskHandle    1
#define configSUPPORT_STATIC_ALLOCATION      1
#define configKERNEL_PROVIDED_STATIC_MEMORY  1
#define configSUPPORT_DYNAMIC_ALLOCATION     0
#define configENABLE_MPU                     0
#ifdef __ARM_PCS_VFP
#define configENABLE_FPU 1
#else
#define configENABLE_FPU 0
#endif
#define configENABLE_TRUSTZONE           0
#define configRUN_FREERTOS_SECURE_ONLY   1
#define configCHECK_HANDLER_INSTALLATION 1
#define INCLUDE_vTaskDelay               1
#define configASSERT(x)                                                                            \
    do {                                                                                           \
        if (!(x))                                                                                  \
            __builtin_trap();                                                                      \
    } while (0)

#endif
