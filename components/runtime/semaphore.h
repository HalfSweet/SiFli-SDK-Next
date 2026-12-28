#ifndef SF_RUNTIME_SEMAPHORE_H
#define SF_RUNTIME_SEMAPHORE_H

#include <stdbool.h>
#include <stdint.h>

/* Counting semaphore for a task that waits on an interrupt or another task.
 * Zero-initialize storage, initialize once before publishing, never copy, and
 * deinitialize only while no task or ISR uses it. */
#ifdef SF_SEM_EMBEDDED
#include "sf_sem_port.h"
#else
#include <stdatomic.h>
typedef struct {
    atomic_uint count;
    unsigned max;
} sf_sem_port_t;

static inline bool sf_sem_can_block(void)
{
    return true;
}
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    sf_sem_port_t port;
    bool initialized;
} sf_sem_t;

/* The header above also defines
 *
 *     static inline bool sf_sem_can_block(void);
 *
 * It is true when another task can run while this caller waits: a task of a
 * started scheduler with interrupts enabled. Bare metal returns constant false
 * although sf_sem_take can wait there, so drivers keep only their polled path. */

/* 1 <= max <= 65535 and initial <= max. */
bool sf_sem_init(sf_sem_t *sem, uint32_t initial, uint32_t max);

/* Task-only. Returns false from an ISR, on timeout, or for a wait above 60 s.
 * A nonzero wait needs interrupts enabled. Before a scheduler starts, take
 * consumes an available count and never waits. Once it has started, every take,
 * including a zero wait, needs interrupts enabled and an unlocked scheduler.
 * Otherwise it returns false and leaves the count unchanged. Kernel waits are
 * tick-quantized and can end up to one tick early. */
bool sf_sem_take(sf_sem_t *sem, uint32_t wait_ms);

/* Task or ISR. An ISR must use NVIC priority 4 or a larger number. Returns
 * false when the count is already at max. */
bool sf_sem_give(sf_sem_t *sem);

void sf_sem_deinit(sf_sem_t *sem);

#ifdef __cplusplus
}
#endif

#endif
