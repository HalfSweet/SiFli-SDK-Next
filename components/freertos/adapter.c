#include "components/runtime/api.h"
#include "components/runtime/tick.h"
#include "components/runtime/time.h"
#include "components/cmsis/cm33.h"

#include "FreeRTOS.h"
#include "task.h"

static StaticTask_t app_tcb;
static StackType_t app_stack[512];
static void (*application)(void);

static void app_task(void *unused)
{
    (void)unused;
    application();
    __builtin_trap();
}

void sf_sleep_ms(uint32_t ms)
{
    if (ms != 0) {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
}

#if configUSE_IDLE_HOOK
/* An application can supply its own hook. */
__attribute__((weak)) void vApplicationIdleHook(void)
{
    __DSB();
    __WFI();
}
#endif

bool sf_runtime_tick_suspend(void)
{
    /* xTaskCatchUpTicks needs a running scheduler. */
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}

void sf_runtime_tick_resume(uint32_t elapsed_ms)
{
    TickType_t ticks = pdMS_TO_TICKS(elapsed_ms);

    /* xTaskCatchUpTicks replays every tick with driver interrupts masked. Serve
     * them between short runs. Hold back PendSV, which has the lowest priority:
     * a task that ran before the last run would see its next timeout end early.
     * SysTick shares that priority, so count its ticks here. */
    taskENTER_CRITICAL();
    __enable_irq();
    while (ticks) {
        const TickType_t run = ticks < 64 ? ticks : 64;

        xTaskCatchUpTicks(run);
        ticks -= run;
        if (SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) {
            SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
            ++ticks;
        }
        __set_BASEPRI(SCB->SHPR[10]);
        __ISB();
        portDISABLE_INTERRUPTS();
    }
    taskEXIT_CRITICAL();
}

_Noreturn void sf_runtime_start(void (*run)(void))
{
    application = run;
    TaskHandle_t task =
        xTaskCreateStatic(app_task, "app", 512, NULL, tskIDLE_PRIORITY + 1, app_stack, &app_tcb);
    configASSERT(task);
    vTaskStartScheduler();
    __builtin_trap();
}
