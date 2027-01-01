#include "components/dma/port.h"
#include "components/dma/irq.h"
#include "components/power/lock.h"
#include "components/runtime/mutex.h"
#include "components/runtime/semaphore.h"
#include <stdatomic.h>

enum { CHANNELS = 8, POOL_WAIT_MS = 1000, IDLE_MS = 100 };

typedef struct {
    /* A zero token hands the slot back to the allocator. Only the allocator
     * changes request, and only the current owner operates the transfer. */
    _Atomic(uint32_t) token;
    sf_dma_request_t request;
    atomic_bool running;
    sf_dma_mode_t mode;
    sf_dma_callback_t callback;
    void *user;
    bool expect_half;
    sf_sem_t done; /* Wakes the owner of a DMA_WAIT transfer. */
} lease_t;

static sf_mutex_t pool;
static uint32_t allowed;
static uint32_t generation;
static lease_t slots[CHANNELS];

static unsigned number(sf_dma_channel_t channel)
{
    return (channel.token & 7u) + 1;
}

static lease_t *lookup(sf_dma_channel_t channel)
{
    lease_t *slot = &slots[number(channel) - 1];
    uint32_t current = atomic_load_explicit(&slot->token, memory_order_acquire);
    return current && current == channel.token ? slot : NULL;
}

sf_err_t sf_dma_init(uint32_t channel_mask)
{
    if (!channel_mask || channel_mask >= (1u << CHANNELS)) {
        return SF_ERR_INVALID_ARG;
    }
    if (allowed || !sf_mutex_init(&pool)) {
        return SF_ERR_INVALID_STATE;
    }
    for (unsigned i = 0; i < CHANNELS; ++i) {
        if ((channel_mask & (1u << i)) && !sf_sem_init(&slots[i].done, 0, 1)) {
            return SF_ERR_NO_MEM;
        }
    }
    sf_dma_port_enable();
    allowed = channel_mask;
    return SF_OK;
}

sf_err_t sf_dma_acquire(sf_dma_request_t request, sf_dma_channel_t *out)
{
    if (!out || (unsigned)request > SF_DMA_AUDPRC_RX1) {
        return SF_ERR_INVALID_ARG;
    }
    if (!sf_dma_port_width(request)) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!allowed) {
        return SF_ERR_INVALID_STATE;
    }
    if (!sf_mutex_take(&pool, POOL_WAIT_MS)) {
        return SF_ERR_TIMEOUT;
    }
    unsigned index = CHANNELS;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        if (atomic_load_explicit(&slots[i].token, memory_order_acquire)) {
            /* A peripheral request cannot be routed to two clients. */
            if (request != SF_DMA_MEMORY && request == slots[i].request) {
                index = CHANNELS;
                break;
            }
        } else if (index == CHANNELS && (allowed & (1u << i)) && sf_dma_port_available(i + 1)) {
            index = i;
        }
    }
    if (index < CHANNELS) {
        sf_dma_port_select(index + 1, request);
        generation += CHANNELS;
        if (!generation) {
            generation = CHANNELS;
        }
        uint32_t token = generation | index;
        slots[index].request = request;
        slots[index].running = false;
        atomic_store_explicit(&slots[index].token, token, memory_order_release);
        out->token = token;
    }
    sf_mutex_give(&pool);
    return index == CHANNELS ? SF_ERR_BUSY : SF_OK;
}

sf_err_t sf_dma_release(sf_dma_channel_t channel)
{
    lease_t *slot = lookup(channel);
    if (!slot) {
        return SF_ERR_INVALID_STATE;
    }
    if (slot->running) {
        return SF_ERR_BUSY;
    }
    /* A terminal IRQ can release this lease and wake another allocator. */
    return atomic_compare_exchange_strong(&slot->token, &channel.token, 0) ? SF_OK
                                                                           : SF_ERR_INVALID_STATE;
}

static bool matches_request(sf_dma_request_t request, const void *dst, const void *src)
{
    if (request >= SF_DMA_AUDPRC_TX0) {
        return request < SF_DMA_AUDPRC_RX0 ? !dst && src : dst && !src;
    }
    if (request >= SF_DMA_PTM1_RX0) {
        return request < SF_DMA_PTM1_TX0 ? dst && !src : !dst && src;
    }
    switch (request) {
    case SF_DMA_MEMORY:
        return dst && src;
    case SF_DMA_SPI1_RX:
    case SF_DMA_SPI2_RX:
    case SF_DMA_UART1_RX:
    case SF_DMA_UART2_RX:
    case SF_DMA_UART3_RX:
        return dst && !src;
    case SF_DMA_SPI1_TX:
    case SF_DMA_SPI2_TX:
    case SF_DMA_UART1_TX:
    case SF_DMA_UART2_TX:
    case SF_DMA_UART3_TX:
        return !dst && src;
    default:
        return false;
    }
}

static sf_err_t start(sf_dma_channel_t channel, void *dst, const void *src, size_t size,
                      sf_dma_mode_t mode, sf_dma_callback_t cb, void *user)
{
    if (!size || size > SF_DMA_MAX_SIZE || (!dst && !src) || (mode != DMA_WAIT && !cb)) {
        return SF_ERR_INVALID_ARG;
    }
    /* A terminal IRQ may invalidate the token. Check it under the same
     * interrupt mask that publishes the next transfer. */
    uint32_t mask = sf_dma_irq_save();
    lease_t *slot = lookup(channel);
    if (!slot) {
        sf_dma_irq_restore(mask);
        return SF_ERR_INVALID_STATE;
    }
    if (slot->running) {
        sf_dma_irq_restore(mask);
        return SF_ERR_BUSY;
    }
    if (!matches_request(slot->request, dst, src)) {
        sf_dma_irq_restore(mask);
        return SF_ERR_INVALID_STATE;
    }
    const unsigned width = sf_dma_port_width(slot->request);
    if (((uintptr_t)dst | (uintptr_t)src | size) % width ||
        (mode == DMA_RING && size / width % 2)) {
        sf_dma_irq_restore(mask);
        return SF_ERR_INVALID_ARG;
    }

    /* A one-byte copy can finish as soon as EN is written. Publish all of
     * the callback state before enabling the interrupt and restoring PRIMASK. */
    slot->mode = mode;
    slot->callback = cb;
    slot->user = user;
    slot->expect_half = true;
    slot->running = true;
    sf_err_t err = sf_dma_port_start(number(channel), slot->request, dst, src, size, mode);
    if (err == SF_OK) {
        sf_power_acquire(); /* The terminal IRQ is still masked. */
    } else {
        slot->running = false;
        slot->callback = NULL;
        slot->user = NULL;
    }
    sf_dma_irq_restore(mask);
    return err;
}

sf_err_t sf_dma_start_rx(sf_dma_channel_t channel, void *data, size_t size)
{
    return start(channel, data, NULL, size, DMA_WAIT, NULL, NULL);
}

sf_err_t sf_dma_start_tx(sf_dma_channel_t channel, const void *data, size_t size)
{
    return start(channel, NULL, data, size, DMA_WAIT, NULL, NULL);
}

static bool valid_copy(void *dst, const void *src, size_t size)
{
    uintptr_t a = (uintptr_t)dst, b = (uintptr_t)src;
    return a && b && (a < b ? b - a : a - b) >= size;
}

sf_err_t sf_dma_start_copy(sf_dma_channel_t channel, void *dst, const void *src, size_t size)
{
    if (!valid_copy(dst, src, size)) {
        return SF_ERR_INVALID_ARG;
    }
    return start(channel, dst, src, size, DMA_WAIT, NULL, NULL);
}

sf_err_t sf_dma_copy_async(sf_dma_channel_t channel, void *dst, const void *src, size_t size,
                           sf_dma_callback_t cb, void *user)
{
    if (!valid_copy(dst, src, size)) {
        return SF_ERR_INVALID_ARG;
    }
    return start(channel, dst, src, size, DMA_ONCE, cb, user);
}

sf_err_t sf_dma_rx_async(sf_dma_channel_t channel, void *dst, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    return start(channel, dst, NULL, size, circular ? DMA_RING : DMA_ONCE, cb, user);
}

sf_err_t sf_dma_tx_async(sf_dma_channel_t channel, const void *src, size_t size, bool circular,
                         sf_dma_callback_t cb, void *user)
{
    return start(channel, NULL, src, size, circular ? DMA_RING : DMA_ONCE, cb, user);
}

static void finish(unsigned channel, lease_t *slot)
{
    sf_dma_port_stop(channel);
    slot->callback = NULL;
    slot->user = NULL;
    slot->running = false;
    sf_power_release();
}

sf_err_t sf_dma_cancel(sf_dma_channel_t channel)
{
    uint32_t mask = sf_dma_irq_save();
    lease_t *slot = lookup(channel);
    if (slot && slot->running) {
        finish(number(channel), slot);
    }
    sf_dma_irq_restore(mask);
    return slot ? SF_OK : SF_ERR_INVALID_STATE;
}

size_t sf_dma_remaining(sf_dma_channel_t channel)
{
    const uint32_t mask = sf_dma_irq_save();
    const lease_t *slot = lookup(channel);
    const size_t left = slot && slot->running ? sf_dma_port_remaining(number(channel)) *
                                                    sf_dma_port_width(slot->request)
                                              : 0;
    sf_dma_irq_restore(mask);
    return left;
}

void sf_dma_handle_irq(unsigned channel)
{
    if (channel < 1 || channel > CHANNELS || !(allowed & (1u << (channel - 1)))) {
        return;
    }
    lease_t *slot = &slots[channel - 1];
    if (!slot->running) {
        return;
    }
    if (slot->mode == DMA_WAIT) {
        /* Leave the flags for the task, which owns the result and the stop. */
        sf_dma_port_listen(channel, false);
        sf_sem_give(&slot->done);
        return;
    }
    uint32_t flags = sf_dma_port_ack(channel);
    if (!flags) {
        return;
    }
    sf_dma_callback_t cb = slot->callback;
    void *user = slot->user;
    if (slot->mode == DMA_RING) {
        /* If HT and TC piled up the first half is already in use. Stop
         * instead of passing an overwritten half to the application. */
        if (flags == (slot->expect_half ? DMA_HT : DMA_TC)) {
            slot->expect_half = !slot->expect_half;
            cb(flags == DMA_HT ? SF_DMA_HALF : SF_DMA_FULL, user);
            return;
        }
    }
    sf_dma_event_t event = slot->mode == DMA_ONCE && flags == DMA_TC ? SF_DMA_DONE : SF_DMA_ERROR;
    finish(channel, slot);
    /* The callback may release the lease. Never touch the slot after it. */
    cb(event, user);
}

/* The interrupt is only a wake-up hint. sf_dma_port_wait still reads the final
 * flags, so a missed or spurious wake-up costs time and never correctness. */
static void sleep_until_done(unsigned channel, lease_t *slot)
{
    (void)sf_sem_take(&slot->done, 0); /* Discard a wake-up that raced a timeout. */
    uint32_t remaining = sf_dma_port_remaining(channel);
    sf_dma_port_listen(channel, true);
    while (!sf_sem_take(&slot->done, IDLE_MS)) {
        uint32_t next = sf_dma_port_remaining(channel);
        if (next == remaining) {
            break;
        }
        remaining = next;
    }
    sf_dma_port_listen(channel, false);
}

sf_err_t sf_dma_wait(sf_dma_channel_t channel)
{
    uint32_t mask = sf_dma_irq_save();
    lease_t *slot = lookup(channel);
    bool waiting = slot && slot->running && slot->mode == DMA_WAIT;
    sf_dma_irq_restore(mask);
    if (!waiting) {
        return SF_ERR_INVALID_STATE;
    }
    if (sf_sem_can_block()) {
        sleep_until_done(number(channel), slot);
    }
    sf_err_t result = sf_dma_port_wait(number(channel));
    sf_dma_cancel(channel);
    return result;
}

sf_err_t sf_dma_copy(void *dst, const void *src, size_t size)
{
    sf_dma_channel_t channel;
    sf_err_t err = sf_dma_acquire(SF_DMA_MEMORY, &channel);
    if (err != SF_OK) {
        return err;
    }
    err = sf_dma_start_copy(channel, dst, src, size);
    if (err == SF_OK) {
        err = sf_dma_wait(channel);
    }
    sf_err_t released = sf_dma_release(channel);
    return err == SF_OK ? released : err;
}
