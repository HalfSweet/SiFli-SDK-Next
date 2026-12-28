#ifndef SF_POLL_DELAY_H
#define SF_POLL_DELAY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Thread mode with exclusive use of SysTick, so only before a scheduler owns
 * it. Each call starts SysTick, sleeps in WFI between milliseconds and stops
 * SysTick again. Enabled interrupts run when the caller has PRIMASK clear. */
void sf_poll_delay_ms(uint32_t ms);

/* Wait until ready(context) returns true, checked at least once and after each
 * interrupt or millisecond. Returns false after timeout_ms. An ISR can set the
 * condition without losing the wakeup. */
bool sf_poll_until(bool (*ready)(void *), void *context, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
