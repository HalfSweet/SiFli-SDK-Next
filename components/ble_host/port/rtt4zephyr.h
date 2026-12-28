#pragma once

/* SiFli's host headers include rtt4zephyr.h for kernel and compiler support.
 * This target supplies that interface using FreeRTOS static objects only. */
#include "host_config.h"
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define CONFIG_LITTLE_ENDIAN           1
#define CONFIG_SYS_CLOCK_TICKS_PER_SEC configTICK_RATE_HZ
#define CONFIG_SYS_CLOCK_EXISTS        1
#define K_HEAP_MEM_POOL_SIZE           0

struct arch_esf;
/* The Host reaches its only HCI driver as the chosen devicetree node and reads
 * the API table from fops. */
struct device {
    const void *fops;
};
extern const struct device sf_host_hci;
#define DT_HAS_CHOSEN(x)             1
#define DT_CHOSEN(x)                 x
#define DT_NODE_HAS_PROP(node, prop) 0
#define DEVICE_DT_GET(node)          (&sf_host_hci)
#define device_is_ready(dev)         true
#ifndef ESHUTDOWN
#define ESHUTDOWN 108
#endif
#define snprintk snprintf
#ifndef __weak
#define __weak __attribute__((weak))
#endif
#define __noasan
#ifndef __fallthrough
#define __fallthrough __attribute__((fallthrough))
#endif
#define __maybe_unused __attribute__((unused))
#define __noinit
#ifndef __deprecated
#define __deprecated
#endif
#define __must_check
#define __syscall
#define __subsystem
#define __printf_like(...)
#define CODE_UNREACHABLE        __builtin_unreachable()
#define BUILD_ASSERT(cond, ...) _Static_assert(cond, #cond)
#define ALWAYS_INLINE           inline __attribute__((always_inline))
#define Z_DECL_ALIGN(t)         t
#define LOG_MODULE_DECLARE(...)
#define ARG_UNUSED(x)        (void)(x)
#define likely(x)            __builtin_expect(!!(x), 1)
#define unlikely(x)          __builtin_expect(!!(x), 0)
#define POPCOUNT(x)          __builtin_popcount(x)
#define IS_PTR_ALIGNED(p, t) (((uintptr_t)(p) % __alignof(t)) == 0)
#define k_oops()             sf_host_oops()
_Noreturn void sf_host_oops(void);
#define UNALIGNED_GET(p)                                                                           \
    __extension__({                                                                                \
        __typeof__(*(p)) _v;                                                                       \
        __builtin_memcpy((void *)&_v, (p), sizeof(_v));                                            \
        _v;                                                                                        \
    })

typedef struct {
    TickType_t ticks;
} k_timeout_t;
#define K_MSEC(ms)         ((k_timeout_t){(ms)})
#define K_SECONDS(s)       K_MSEC((s) * 1000U)
#define K_FOREVER          K_MSEC(portMAX_DELAY)
#define K_NO_WAIT          K_MSEC(0)
#define K_TIMEOUT_EQ(a, b) ((a).ticks == (b).ticks)
typedef struct {
    TickType_t start, delay;
} k_timepoint_t;
#define sys_timepoint_calc(t) ((k_timepoint_t){xTaskGetTickCount(), (t).ticks})
k_timeout_t sys_timepoint_timeout(k_timepoint_t t);

typedef struct k_thread {
    StaticTask_t tcb;
} *k_tid_t;
struct k_work_q {
    struct k_thread thread;
};
extern struct k_work_q k_sys_work_q;
#define k_current_get()            ((k_tid_t)xTaskGetCurrentTaskHandle())
#define k_sys_work_q_get()         (&k_sys_work_q)
#define k_work_queue_thread_get(q) (&(q)->thread)

/* Sorted by deadline, with FIFO ordering for equal deadlines. */
struct k_work {
    void (*handler)(struct k_work *);
    struct k_work *next;
    TickType_t due;
};
struct k_work_delayable {
    struct k_work work;
};
struct k_work_sync {
    int unused;
};
#define K_WORK_QUEUED                 1
#define K_WORK_DELAYED                2
#define Z_WORK_INITIALIZER(h)         {.handler = (h)}
#define K_WORK_DEFINE(x, h)           struct k_work x = Z_WORK_INITIALIZER(h)
#define k_work_init(w, h)             (*(w) = (struct k_work)Z_WORK_INITIALIZER(h))
#define k_work_init_delayable(w, h)   k_work_init(&(w)->work, h)
#define k_work_delayable_from_work(w) ((struct k_work_delayable *)(w))
int k_work_submit(struct k_work *work);
#define k_work_submit_to_queue(q, w) k_work_submit(w)
int k_work_reschedule(struct k_work_delayable *w, k_timeout_t delay);
int k_work_schedule(struct k_work_delayable *w, k_timeout_t delay);
int k_work_cancel_delayable(struct k_work_delayable *w);
bool k_work_cancel_delayable_sync(struct k_work_delayable *w, struct k_work_sync *sync);
int k_work_delayable_busy_get(struct k_work_delayable *w);
bool k_work_flush(struct k_work *w, struct k_work_sync *sync);

struct k_sem {
    StaticSemaphore_t storage;
    SemaphoreHandle_t handle;
    unsigned limit;
};
#define K_SEM_MAX_LIMIT UINT32_MAX
#define K_SEM_DEFINE(x, a, b)                                                                      \
    struct k_sem x = {.limit = b};                                                                 \
    _Static_assert((a) == 0, "only empty static semaphores")
int k_sem_init(struct k_sem *s, unsigned n, unsigned limit);
void k_sem_give(struct k_sem *s);
int k_sem_take(struct k_sem *s, k_timeout_t timeout);
unsigned k_sem_count_get(struct k_sem *s);

/* Recursive. The settings tree saves records while it commits loaded ones. */
struct k_mutex {
    StaticSemaphore_t storage;
    SemaphoreHandle_t handle;
    TaskHandle_t owner;
    unsigned depth;
};
#define K_MUTEX_DEFINE(x) struct k_mutex x
int k_mutex_lock(struct k_mutex *m, k_timeout_t timeout);
int k_mutex_unlock(struct k_mutex *m);
#define k_sleep(t) vTaskDelay((t).ticks)

struct k_fifo {
    struct k_queue {
        void *head, *tail;
    } _queue;
};
#define k_lifo                k_fifo
#define K_FIFO_DEFINE(x)      struct k_fifo x
#define Z_LIFO_INITIALIZER(x) {0}
#define k_fifo_init(f)        (*(f) = (struct k_fifo){0})
#define k_fifo_is_empty(f)    (!k_fifo_peek_head(f))
#define k_fifo_peek_head(f)   ((f)->_queue.head)
void *k_fifo_get(struct k_fifo *q, k_timeout_t t);
void k_fifo_put(struct k_fifo *q, void *p);
void k_queue_prepend(struct k_queue *q, void *p);
#define k_lifo_put(q, p) k_queue_prepend(&(q)->_queue, p)
#define k_lifo_get(q, t) k_fifo_get(q, t)

struct k_spinlock {
    int unused;
};
typedef unsigned int k_spinlock_key_t;
#define irq_lock() (taskENTER_CRITICAL(), 0U)
#define irq_unlock(key)                                                                            \
    do {                                                                                           \
        (void)(key);                                                                               \
        taskEXIT_CRITICAL();                                                                       \
    } while (0)
#define k_spin_lock(l)        irq_lock()
#define k_spin_unlock(l, key) irq_unlock(key)
#define k_sched_lock()        vTaskSuspendAll()
#define k_sched_unlock()      (void)xTaskResumeAll()

/* The peripheral profile raises this signal but has no poll-based TX thread. */
struct k_poll_signal {
    bool signaled;
};
#define K_POLL_SIGNAL_INITIALIZER(x) {false}
#define k_poll_signal_raise(s, v)    ((s)->signaled = true)

struct k_mem_slab {
    uint8_t *data;
    size_t size;
    unsigned count;
    uint32_t used;
};
#define K_MEM_SLAB_DEFINE(n, s, c, a)                                                              \
    static uint8_t n##_blocks[c][s] __aligned(a);                                                  \
    _Static_assert((c) <= 32, "slab size");                                                        \
    static struct k_mem_slab n = {&n##_blocks[0][0], s, c, 0}
int k_mem_slab_alloc(struct k_mem_slab *s, void **p, k_timeout_t t);
void k_mem_slab_free(struct k_mem_slab *s, void *p);

int sf_host_work_start(void);
