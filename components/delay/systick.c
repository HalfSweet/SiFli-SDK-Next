#include "components/delay/delay.h"
#include "components/cmsis/cm33.h"

#define RUN (SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk)

static bool never(void *context)
{
    (void)context;
    return false;
}

/* The counter runs freely and COUNTFLAG accounts for each millisecond. With
 * PRIMASK set, the SysTick exception only ends WFI. It is never taken, so the
 * vector stays unused. Returns 1 when another millisecond has elapsed. */
static uint32_t wait_tick(void)
{
    if (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) {
        return 1;
    }
    SysTick->CTRL = RUN | SysTick_CTRL_TICKINT_Msk;
    /* A wrap just before TICKINT took effect pends nothing. */
    uint32_t elapsed = (SysTick->CTRL >> SysTick_CTRL_COUNTFLAG_Pos) & 1;
    if (!elapsed) {
        __DSB();
        __WFI();
    }
    SysTick->CTRL = RUN;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    __DSB();
    return elapsed;
}

/* Bare metal owns SysTick exclusively. The RTOS image never links this object. */
bool sf_poll_until(bool (*ready)(void *), void *context, uint32_t timeout_ms)
{
    if (ready(context)) {
        return true;
    }
    if (!timeout_ms) {
        return false;
    }
    SysTick->CTRL = 0;
    SysTick->LOAD = sf_clock_get_hz(SF_CLOCK_HCLK) / 1000u - 1u;
    SysTick->VAL = 0;
    SysTick->CTRL = RUN;
    const uint32_t masked = __get_PRIMASK();
    bool done;
    do {
        /* An interrupt between the test and WFI stays pending and ends it. */
        __disable_irq();
        done = ready(context);
        if (!done) {
            timeout_ms -= wait_tick();
        }
        __set_PRIMASK(masked);
        __ISB();
    } while (!done && timeout_ms);
    SysTick->CTRL = 0;
    return done || ready(context);
}

void sf_poll_delay_ms(uint32_t ms)
{
    sf_poll_until(never, 0, ms);
}
