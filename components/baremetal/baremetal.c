#include "components/runtime/api.h"
#include "components/runtime/tick.h"
#include "components/runtime/time.h"
#include "components/cmsis/cm33.h"
#include "components/delay/delay.h"

void sf_sleep_ms(uint32_t ms)
{
    sf_poll_delay_ms(ms);
}

bool sf_runtime_tick_suspend(void)
{
    return true;
}

void sf_runtime_tick_resume(uint32_t elapsed_ms)
{
    (void)elapsed_ms; /* No time base outlives a sf_sleep_ms call. */
    __enable_irq();
}

_Noreturn void sf_runtime_start(void (*run)(void))
{
    /* Every runtime enters the application with interrupts enabled. */
    __enable_irq();
    run();
    __builtin_trap();
}
