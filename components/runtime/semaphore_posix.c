#define _POSIX_C_SOURCE 200809L
#include "components/runtime/semaphore.h"

#include <time.h>

bool sf_sem_init(sf_sem_t *sem, uint32_t initial, uint32_t max)
{
    if (!sem || sem->initialized || !max || max > 65535 || initial > max) {
        return false;
    }
    atomic_init(&sem->port.count, initial);
    sem->port.max = max;
    sem->initialized = true;
    return true;
}

static uint64_t now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

bool sf_sem_take(sf_sem_t *sem, uint32_t wait_ms)
{
    if (!sem || !sem->initialized || wait_ms > 60000) {
        return false;
    }
    /* Poll on the host like the mutex. macOS has no sem_timedwait. */
    const uint64_t start = now_ms();
    for (;;) {
        unsigned count = atomic_load(&sem->port.count);
        while (count) {
            if (atomic_compare_exchange_weak(&sem->port.count, &count, count - 1)) {
                return true;
            }
        }
        if (now_ms() - start >= wait_ms) {
            return false;
        }
        nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
    }
}

bool sf_sem_give(sf_sem_t *sem)
{
    if (!sem || !sem->initialized) {
        return false;
    }
    unsigned count = atomic_load(&sem->port.count);
    while (count < sem->port.max) {
        if (atomic_compare_exchange_weak(&sem->port.count, &count, count + 1)) {
            return true;
        }
    }
    return false;
}

void sf_sem_deinit(sf_sem_t *sem)
{
    if (sem) {
        sem->initialized = false;
    }
}
