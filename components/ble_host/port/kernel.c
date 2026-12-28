/* FreeRTOS primitives used by the peripheral build of SiFli's Zephyr Host.
 * All entry points run in task context on a single CPU. */
#include "rtt4zephyr.h"

_Static_assert(configTICK_RATE_HZ == 1000, "Host timeouts are in milliseconds");

k_timeout_t sys_timepoint_timeout(k_timepoint_t t)
{
    TickType_t elapsed = xTaskGetTickCount() - t.start;
    if (t.delay == portMAX_DELAY) {
        return K_FOREVER;
    }
    return K_MSEC(elapsed < t.delay ? t.delay - elapsed : 0);
}

int k_sem_init(struct k_sem *sem, unsigned initial, unsigned limit)
{
    sem->limit = limit;
    sem->handle = xSemaphoreCreateCountingStatic(limit, initial, &sem->storage);
    return sem->handle ? 0 : -ENOMEM;
}

/* File-scope semaphores start empty and are created on first use. */
static SemaphoreHandle_t semaphore(struct k_sem *sem)
{
    taskENTER_CRITICAL();
    if (!sem->handle) {
        k_sem_init(sem, 0, sem->limit);
    }
    taskEXIT_CRITICAL();
    return sem->handle;
}

void k_sem_give(struct k_sem *sem)
{
    xSemaphoreGive(semaphore(sem));
}

int k_sem_take(struct k_sem *sem, k_timeout_t timeout)
{
    if (xSemaphoreTake(semaphore(sem), timeout.ticks) == pdTRUE) {
        return 0;
    }
    return timeout.ticks ? -EAGAIN : -EBUSY;
}

unsigned k_sem_count_get(struct k_sem *sem)
{
    return uxSemaphoreGetCount(semaphore(sem));
}

int k_mutex_lock(struct k_mutex *mutex, k_timeout_t timeout)
{
    taskENTER_CRITICAL();
    if (!mutex->handle) {
        mutex->handle = xSemaphoreCreateMutexStatic(&mutex->storage);
    }
    taskEXIT_CRITICAL();
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    if (mutex->owner != self) {
        if (xSemaphoreTake(mutex->handle, timeout.ticks) != pdTRUE) {
            return -EAGAIN;
        }
        mutex->owner = self;
    }
    ++mutex->depth;
    return 0;
}

int k_mutex_unlock(struct k_mutex *mutex)
{
    if (!--mutex->depth) {
        mutex->owner = NULL;
        xSemaphoreGive(mutex->handle);
    }
    return 0;
}

/* The first word of a queued net_buf or bt_conn_tx is its intrusive link. */
void k_fifo_put(struct k_fifo *fifo, void *item)
{
    struct k_queue *q = &fifo->_queue;
    void *end = NULL;
    taskENTER_CRITICAL();
    memcpy(item, &end, sizeof(end));
    if (q->tail) {
        memcpy(q->tail, &item, sizeof(item));
    } else {
        q->head = item;
    }
    q->tail = item;
    taskEXIT_CRITICAL();
}

void k_queue_prepend(struct k_queue *q, void *item)
{
    taskENTER_CRITICAL();
    memcpy(item, &q->head, sizeof(q->head));
    if (!q->head) {
        q->tail = item;
    }
    q->head = item;
    taskEXIT_CRITICAL();
}

static bool wait_for_buffer(k_timepoint_t end)
{
    if (!sys_timepoint_timeout(end).ticks) {
        return false;
    }
    vTaskDelay(1);
    return true;
}

void *k_fifo_get(struct k_fifo *fifo, k_timeout_t timeout)
{
    struct k_queue *q = &fifo->_queue;
    k_timepoint_t end = sys_timepoint_calc(timeout);
    do {
        taskENTER_CRITICAL();
        void *item = q->head;
        if (item) {
            memcpy(&q->head, item, sizeof(q->head));
            if (!q->head) {
                q->tail = NULL;
            }
        }
        taskEXIT_CRITICAL();
        if (item) {
            return item;
        }
    } while (wait_for_buffer(end));
    return NULL;
}

int k_mem_slab_alloc(struct k_mem_slab *slab, void **out, k_timeout_t timeout)
{
    k_timepoint_t end = sys_timepoint_calc(timeout);
    do {
        taskENTER_CRITICAL();
        uint32_t free_bits = ~slab->used & (UINT32_MAX >> (32 - slab->count));
        if (free_bits) {
            unsigned i = __builtin_ctz(free_bits);
            slab->used |= 1UL << i;
            *out = slab->data + i * slab->size;
            taskEXIT_CRITICAL();
            return 0;
        }
        taskEXIT_CRITICAL();
    } while (wait_for_buffer(end));
    return -ENOMEM;
}

void k_mem_slab_free(struct k_mem_slab *slab, void *item)
{
    size_t offset = (uintptr_t)item - (uintptr_t)slab->data;
    unsigned i = offset / slab->size;
    taskENTER_CRITICAL();
    configASSERT(i < slab->count && !(offset % slab->size) && (slab->used & (1UL << i)));
    slab->used &= ~(1UL << i);
    taskEXIT_CRITICAL();
}

/* TX, non-priority RX, ATT timers and connection callbacks share one queue.
 * Unlink before invoking handlers so they can re-submit or free themselves. */
struct k_work_q k_sys_work_q;
static struct k_work *pending, *running;
static StackType_t work_stack[1536];
static TaskHandle_t worker;

static struct k_work **find_work(struct k_work *work)
{
    struct k_work **link = &pending;
    while (*link && *link != work) {
        link = &(*link)->next;
    }
    return link;
}

static int schedule(struct k_work *work, TickType_t delay, bool replace)
{
    taskENTER_CRITICAL();
    struct k_work **link = find_work(work);
    if (*link) {
        if (!replace) {
            taskEXIT_CRITICAL();
            return 0;
        }
        *link = work->next;
    }
    work->due = xTaskGetTickCount() + delay;
    link = &pending;
    while (*link && (int32_t)((*link)->due - work->due) <= 0) {
        link = &(*link)->next;
    }
    work->next = *link;
    *link = work;
    taskEXIT_CRITICAL();
    xTaskNotifyGive(worker);
    return 1;
}

int k_work_submit(struct k_work *work)
{
    return schedule(work, 0, false);
}

int k_work_schedule(struct k_work_delayable *item, k_timeout_t delay)
{
    return schedule(&item->work, delay.ticks, false);
}

int k_work_reschedule(struct k_work_delayable *item, k_timeout_t delay)
{
    return schedule(&item->work, delay.ticks, true);
}

int k_work_cancel_delayable(struct k_work_delayable *item)
{
    taskENTER_CRITICAL();
    struct k_work **link = find_work(&item->work);
    if (*link) {
        *link = item->work.next;
    }
    taskEXIT_CRITICAL();
    return 0;
}

bool k_work_cancel_delayable_sync(struct k_work_delayable *item, struct k_work_sync *sync)
{
    k_work_cancel_delayable(item);
    return k_work_flush(&item->work, sync);
}

int k_work_delayable_busy_get(struct k_work_delayable *item)
{
    taskENTER_CRITICAL();
    bool queued = *find_work(&item->work) != NULL;
    taskEXIT_CRITICAL();
    return queued ? K_WORK_QUEUED : 0;
}

bool k_work_flush(struct k_work *work, struct k_work_sync *sync)
{
    (void)sync;
    bool waited = false;
    for (;;) {
        taskENTER_CRITICAL();
        bool busy = running == work || *find_work(work);
        taskEXIT_CRITICAL();
        if (!busy) {
            return waited;
        }
        configASSERT(xTaskGetCurrentTaskHandle() != worker);
        vTaskDelay(1);
        waited = true;
    }
}

static void work_task(void *unused)
{
    (void)unused;
    for (;;) {
        taskENTER_CRITICAL();
        struct k_work *item = pending;
        int32_t remaining = item ? (int32_t)(item->due - xTaskGetTickCount()) : 0;
        if (item && remaining <= 0) {
            pending = item->next;
            running = item;
            taskEXIT_CRITICAL();
            item->handler(item);
            taskENTER_CRITICAL();
            running = NULL;
            taskEXIT_CRITICAL();
        } else {
            taskEXIT_CRITICAL();
            ulTaskNotifyTake(pdTRUE, item ? (TickType_t)remaining : portMAX_DELAY);
        }
    }
}

int sf_host_work_start(void)
{
    worker = xTaskCreateStatic(work_task, "ble-host", sizeof(work_stack) / sizeof(work_stack[0]),
                               NULL, 2, work_stack, &k_sys_work_q.thread.tcb);
    return worker ? 0 : -ENOMEM;
}
