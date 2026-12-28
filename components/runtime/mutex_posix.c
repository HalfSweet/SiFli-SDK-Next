#define _POSIX_C_SOURCE 200809L
#include "components/runtime/mutex.h"

#include <errno.h>
#include <time.h>

bool sf_mutex_init(sf_mutex_t *mutex)
{
    if (!mutex || mutex->initialized || pthread_mutex_init(&mutex->port, NULL)) {
        return false;
    }
    mutex->initialized = true;
    return true;
}

static uint64_t now_ns(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000u + now.tv_nsec;
}

bool sf_mutex_take(sf_mutex_t *mutex, uint32_t wait_ms)
{
    if (!mutex || !mutex->initialized || wait_ms > 60000) {
        return false;
    }
    if (!wait_ms) {
        return pthread_mutex_trylock(&mutex->port) == 0;
    }
    /* macOS lacks pthread_mutex_timedlock. Poll only on the host, with a
     * monotonic deadline so clock adjustments cannot lengthen a test. */
    const uint64_t deadline = now_ns() + wait_ms * 1000000ULL;
    do {
        int status = pthread_mutex_trylock(&mutex->port);
        if (status != EBUSY) {
            return status == 0;
        }
        nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
    } while (now_ns() < deadline);
    return false;
}

void sf_mutex_give(sf_mutex_t *mutex)
{
    if (mutex && mutex->initialized) {
        pthread_mutex_unlock(&mutex->port);
    }
}

void sf_mutex_deinit(sf_mutex_t *mutex)
{
    if (mutex && mutex->initialized && pthread_mutex_destroy(&mutex->port) == 0) {
        mutex->initialized = false;
    }
}
