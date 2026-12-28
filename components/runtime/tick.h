#ifndef SF_RUNTIME_TICK_H
#define SF_RUNTIME_TICK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bracket a period in which the caller stops SysTick. Task context, interrupts
 * enabled. False when the kernel cannot absorb a time jump, because the
 * scheduler is suspended or not started. */
bool sf_runtime_tick_suspend(void);
/* Call once after a successful suspend, with PRIMASK set if SysTick was stopped.
 * Credits the time before another task can run, so no task starts a timeout on
 * the old tick count. Returns with interrupts enabled. */
void sf_runtime_tick_resume(uint32_t elapsed_ms);

#ifdef __cplusplus
}
#endif
#endif
