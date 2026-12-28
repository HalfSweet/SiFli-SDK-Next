#include "components/runtime/api.h"
#include "components/runtime/tick.h"
#include "components/runtime/time.h"
#include "components/cmsis/cm33.h"

#include "cmsis_os2.h"
#include "os_tick.h"
#include "rtx_os.h"

_Static_assert(OS_TICK_FREQ == 1000U, "RTX5 sleep and mutex timeouts use millisecond ticks");

static osRtxThread_t app_tcb;
static uint64_t app_stack[256];
static void (*application)(void);

static void app_task(void *unused)
{
    (void)unused;
    application();
    __builtin_trap();
}

void sf_sleep_ms(uint32_t ms)
{
    if (ms != 0 && osDelay(ms) != osOK) {
        __builtin_trap();
    }
}

/* Replaces the busy loop in RTX_Config.c. An application can supply its own. */
__attribute__((weak)) _Noreturn void osRtxIdleThread(void *unused)
{
    (void)unused;
    for (;;) {
        __DSB();
        __WFI();
    }
}

/* Stack, ISR queue and SVC errors are programming faults. Record them. An
 * application can supply its own handler. */
__attribute__((weak)) uint32_t osRtxErrorNotify(uint32_t code, void *object)
{
    (void)code; /* Stacked as r0 and r1 in the fault record. */
    (void)object;
    __builtin_trap();
}

bool sf_runtime_tick_suspend(void)
{
    /* Leave the scheduler running. A suspended RTX defers the thread switch of
     * an interrupt that still arrives, and the caller would sleep over it. */
    return osKernelGetState() == osKernelRunning;
}

void sf_runtime_tick_resume(uint32_t elapsed_ms)
{
    if (!elapsed_ms) {
        __enable_irq();
        return;
    }
    /* RTX accepts a time jump only from the suspended state, and the SVC that
     * enters it needs interrupts enabled. Block thread switches first, as the
     * kernel itself does. osKernelResume undoes both. */
    OS_Tick_Disable();
    osRtxInfo.kernel.blocked = 1;
    __enable_irq();
    osKernelSuspend();
    osKernelResume(elapsed_ms);
}

_Noreturn void sf_runtime_start(void (*run)(void))
{
    const osThreadAttr_t attr = {
        .name = "app",
        .cb_mem = &app_tcb,
        .cb_size = sizeof(app_tcb),
        .stack_mem = app_stack,
        .stack_size = sizeof(app_stack),
        .priority = osPriorityNormal,
    };
    application = run;
    /* RTX rejects kernel initialization with PRIMASK set. */
    __enable_irq();
    if (osKernelInitialize() == osOK && osThreadNew(app_task, NULL, &attr)) {
        osKernelStart();
    }
    __builtin_trap();
}
