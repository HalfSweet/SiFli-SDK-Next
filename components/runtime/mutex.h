#ifndef SF_RUNTIME_MUTEX_H
#define SF_RUNTIME_MUTEX_H

#include <stdbool.h>
#include <stdint.h>

/* Private to driver implementations. Zero-initialize storage, initialize once
 * before publishing, never copy, and deinitialize only while quiescent. */
#ifdef SF_MUTEX_EMBEDDED
#include "sf_mutex_port.h"
#else
#include <pthread.h>
typedef pthread_mutex_t sf_mutex_port_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    sf_mutex_port_t port;
    bool initialized;
} sf_mutex_t;

/* Non-recursive and task-only. Take returns false from an ISR, on a busy
 * try (wait_ms == 0), on timeout, or for a wait above 60 s. Only the owner
 * may give. Bare metal and early boot have one caller and never wait.
 * Release all early locks before starting the scheduler. */
bool sf_mutex_init(sf_mutex_t *mutex);
bool sf_mutex_take(sf_mutex_t *mutex, uint32_t wait_ms);
void sf_mutex_give(sf_mutex_t *mutex);
void sf_mutex_deinit(sf_mutex_t *mutex);

#ifdef __cplusplus
}
#endif

#endif
