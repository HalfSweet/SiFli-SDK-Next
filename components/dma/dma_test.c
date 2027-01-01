/* Exercise the manager with a sparse grant and one channel already in use. */
#include "components/dma/port.h"
#include "components/dma/irq.h"
#include "components/memory/regions.h"
#include "components/power/lock.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

enum { GRANT = (1u << 0) | (1u << 3) | (1u << 7) };
static const uint8_t packet[] = {0x00, 0xff, 0x42, 0x80};
static const struct {
    sf_dma_request_t rx, tx;
} requests[] = {
    {SF_DMA_SPI1_RX, SF_DMA_SPI1_TX},   {SF_DMA_SPI2_RX, SF_DMA_SPI2_TX},
    {SF_DMA_UART1_RX, SF_DMA_UART1_TX}, {SF_DMA_UART2_RX, SF_DMA_UART2_TX},
    {SF_DMA_UART3_RX, SF_DMA_UART3_TX},
};
static bool enabled;
static sf_err_t start_result, wait_result;

static bool powered;
static bool external_ready(void)
{
    return powered;
}

/* External transfers are permitted only after the PSRAM driver is ready. */
const sf_mem_dma_span_t sf_mem_dma_spans[] = {
    {0x20020000, 0x10000, true, NULL, 0, 0},
    {0x20010000, 0x10000, false, NULL, SF_MEM_MASTER_GPDMA1, 0},
    {0x12020000, 0x10000, false, NULL, SF_MEM_MASTER_GPDMA1, 0x50000000},
    {0x60f00000, 0x100000, true, external_ready, SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_LCDC, 0},
    {0},
};

static void test_grants(void)
{
    const void *code = (const void *)0x20010000;
    const void *ram = (const void *)0x20020000;
    CHECK(sf_mem_dma_accessible(code, 0x10000, false));
    CHECK(!sf_mem_dma_accessible(code, 1, true));
    CHECK(sf_mem_dma_accessible(ram, 0x10000, true));
    CHECK(sf_mem_dma_accessible(ram, 1024, false));
    CHECK(sf_mem_dma_accessible((const void *)0x2002ffff, 1, true));
    CHECK(!sf_mem_dma_accessible((const void *)0x2002ffff, 2, true));
    CHECK(!sf_mem_dma_accessible((const void *)0x2001ffff, 2, false));
    CHECK(!sf_mem_dma_accessible((const void *)0x20030000, 1, false));
    /* XIP constants are readable through the S-bus alias. The alias itself,
     * writes and flash outside the code partition stay out of reach. */
    const void *flash = (const void *)0x12020010;
    CHECK(sf_mem_master_address(SF_MEM_MASTER_GPDMA1, flash, 16, false) == 0x62020010);
    CHECK(sf_mem_master_address(SF_MEM_MASTER_GPDMA1, ram, 16, true) == 0x20020000);
    CHECK(!sf_mem_dma_accessible(flash, 1, true));
    CHECK(!sf_mem_dma_accessible((const void *)0x12000000, 1, false));
    CHECK(!sf_mem_dma_accessible((const void *)0x62020010, 1, false));
    CHECK(!sf_mem_dma_accessible((const void *)0x60000000, 1, true));
    CHECK(!sf_mem_dma_accessible((const void *)0x60f00000, 1, false));
    const void *external = (const void *)0x60f00000;
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_LCDC, external, 1, true));
    powered = true;
    CHECK(sf_mem_master_accessible(SF_MEM_MASTER_LCDC, external, 32, true));
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_EPIC, external, 1, false));
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_LCDC, ram, 1, true));
    CHECK(!sf_mem_master_accessible(0, ram, 1, false));
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_ALL, external, 1, false));
    for (unsigned write = 0; write < 2; ++write) {
        CHECK(sf_mem_dma_accessible((const void *)0x60f00000, 0x100000, write));
        CHECK(!sf_mem_dma_accessible((const void *)0x60efffff, 2, write));
        CHECK(!sf_mem_dma_accessible((const void *)0x60ffffff, 2, write));
        CHECK(!sf_mem_dma_accessible((const void *)0x10f00000, 1, write));
    }
    CHECK(!sf_mem_dma_accessible((const void *)UINTPTR_MAX, 2, false));
    CHECK(!sf_mem_dma_accessible(ram, SIZE_MAX, true));
    CHECK(!sf_mem_dma_accessible(ram, 0, true));
    CHECK(!sf_mem_dma_accessible(NULL, 1, false));
}

typedef struct {
    sf_dma_request_t request;
    void *dst;
    const void *src;
    size_t size;
    bool running;
    sf_dma_mode_t mode;
    uint32_t flags;
} transfer_t;

static transfer_t transfers[9];
static unsigned wakeups;
static sf_dma_channel_t *release_on_select;

static void *release_lease(void *arg)
{
    sf_dma_channel_t *lease = arg;
    CHECK(sf_dma_release(*lease) == SF_OK);
    return NULL;
}

void sf_dma_port_enable(void)
{
    CHECK(!enabled);
    enabled = true;
}

bool sf_dma_port_available(unsigned channel)
{
    CHECK(enabled && channel >= 1 && channel <= 8);
    return channel != 1 && !transfers[channel].running;
}

/* A chip whose PTM has only its input FIFOs. */
unsigned sf_dma_port_width(sf_dma_request_t request)
{
    if (request >= SF_DMA_AUDPRC_TX0) {
        return 4;
    }
    return request < SF_DMA_PTM1_RX0 ? 1 : request < SF_DMA_PTM1_TX0 ? 4 : 0;
}

void sf_dma_port_select(unsigned channel, sf_dma_request_t request)
{
    CHECK(sf_dma_port_available(channel));
    CHECK(channel == 4 || channel == 8);
    if (release_on_select) {
        /* Keep the allocator occupied until the other owner has returned its lease. */
        pthread_t worker;
        CHECK(pthread_create(&worker, NULL, release_lease, release_on_select) == 0);
        CHECK(pthread_join(worker, NULL) == 0);
        release_on_select = NULL;
    }
    transfers[channel].request = request;
}

sf_err_t sf_dma_port_start(unsigned channel, sf_dma_request_t request, void *dst, const void *src,
                           size_t size, sf_dma_mode_t mode)
{
    CHECK(channel == 4 || channel == 8);
    transfer_t *t = &transfers[channel];
    CHECK(t->request == request && !t->running);
    CHECK(size > 0 && size <= 65535);
    CHECK((request == SF_DMA_MEMORY) == (src && dst));
    t->mode = mode;
    t->flags = 0;
    t->dst = dst;
    t->src = src;
    t->size = size;
    t->running = start_result == SF_OK;
    return start_result;
}

static void *transmit(void *unused)
{
    (void)unused;
    sf_dma_channel_t tx;
    CHECK(sf_dma_acquire(SF_DMA_SPI1_RX, &tx) == SF_ERR_BUSY);
    CHECK(sf_dma_acquire(SF_DMA_SPI1_TX, &tx) == SF_OK);
    CHECK(sf_dma_start_tx(tx, packet, sizeof(packet)) == SF_OK);
    CHECK(sf_dma_wait(tx) == SF_OK);
    CHECK(sf_dma_release(tx) == SF_OK);
    return NULL;
}

sf_err_t sf_dma_port_wait(unsigned channel)
{
    CHECK(channel == 4 || channel == 8);
    transfer_t *t = &transfers[channel];
    CHECK(t->running);
    if (t->request == SF_DMA_SPI1_RX) {
        /* Another owner must be able to acquire, run and release TX while RX waits. */
        pthread_t worker;
        CHECK(pthread_create(&worker, NULL, transmit, NULL) == 0);
        CHECK(pthread_join(worker, NULL) == 0);
        CHECK(t->running);
    }
    if (wait_result == SF_OK) {
        if (t->request == SF_DMA_MEMORY) {
            memcpy(t->dst, t->src, t->size);
        } else {
            CHECK(t->size == sizeof(packet));
            if (t->dst) {
                memcpy(t->dst, packet, t->size);
            } else {
                CHECK(memcmp(t->src, packet, t->size) == 0);
            }
        }
    }
    return wait_result;
}

/* The interrupt of a finished transfer stays pending until the owner listens.
 * A stalled transfer raises nothing and leaves the count unchanged. */
void sf_dma_port_listen(unsigned channel, bool on)
{
    CHECK(transfers[channel].running && transfers[channel].mode == DMA_WAIT);
    if (on && wait_result != SF_ERR_TIMEOUT) {
        ++wakeups;
        sf_dma_handle_irq(channel);
    }
}

uint32_t sf_dma_port_remaining(unsigned channel)
{
    /* The counter of the hardware counts elements. */
    return transfers[channel].size / sf_dma_port_width(transfers[channel].request);
}

uint32_t sf_dma_port_ack(unsigned channel)
{
    transfer_t *t = &transfers[channel];
    CHECK(t->running && t->mode != DMA_WAIT);
    uint32_t flags = t->flags;
    t->flags = 0;
    return flags;
}

void sf_dma_port_stop(unsigned channel)
{
    CHECK(channel == 4 || channel == 8);
    CHECK(transfers[channel].running);
    transfers[channel].running = false;
}

static void test_pool(void)
{
    sf_dma_channel_t a, b, other;
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &a) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_init(0) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_init(GRANT | (1u << 8)) == SF_ERR_INVALID_ARG);
    CHECK(!enabled);
    CHECK(sf_dma_init(GRANT) == SF_OK);
    CHECK(sf_dma_init(0xff) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_acquire((sf_dma_request_t)-1, &a) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_acquire((sf_dma_request_t)(SF_DMA_AUDPRC_RX1 + 1), &a) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_acquire(SF_DMA_PTM1_TX0, &a) == SF_ERR_NOT_SUPPORTED);
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &a) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &b) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &other) == SF_ERR_BUSY);
    CHECK(sf_dma_release(a) == SF_OK);
    CHECK(sf_dma_release(a) == SF_ERR_INVALID_STATE);

    /* Only the just-released slot is free. A copied handle must stay invalid. */
    uint8_t dst[sizeof(packet)] = {0};
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &other) == SF_OK);
    CHECK(sf_dma_start_copy(a, dst, packet, sizeof(packet)) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_copy(other, dst, packet, sizeof(packet)) == SF_OK);
    CHECK(sf_power_holds() == 1); /* A running channel keeps the clocks on. */
    CHECK(sf_dma_cancel(a) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_wait(a) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_wait(other) == SF_OK);
    CHECK(memcmp(dst, packet, sizeof(packet)) == 0);
    CHECK(sf_dma_release(a) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_release(other) == SF_OK);

    /* Hand b to a worker during selection. Its slot must be immediately reusable. */
    release_on_select = &b;
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &other) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &a) == SF_OK);
    CHECK(sf_dma_release(b) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_release(a) == SF_OK);
    CHECK(sf_dma_release(other) == SF_OK);
}

static void record(sf_dma_event_t event, void *user);

static void test_peripherals(void)
{
    sf_dma_channel_t rx, tx, other;
    uint8_t data[sizeof(packet)] = {0};
    CHECK(sf_dma_acquire(SF_DMA_SPI1_RX, &rx) == SF_OK);
    CHECK(sf_dma_start_rx(rx, NULL, sizeof(data)) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_start_tx(rx, packet, sizeof(data)) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_copy(rx, data, packet, sizeof(data)) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_rx(rx, data, sizeof(data)) == SF_OK);
    CHECK(sf_dma_start_rx(rx, data, sizeof(data)) == SF_ERR_BUSY);
    CHECK(sf_dma_release(rx) == SF_ERR_BUSY);
    unsigned before = wakeups;
    CHECK(sf_dma_wait(rx) == SF_OK);
    CHECK(wakeups == before + 2); /* RX and the TX transfer nested in its wait. */
    CHECK(memcmp(data, packet, sizeof(packet)) == 0);
    CHECK(sf_dma_wait(rx) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_release(rx) == SF_OK);

    CHECK(sf_dma_acquire(SF_DMA_UART1_RX, &rx) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_UART1_TX, &tx) == SF_OK);
    memset(data, 0, sizeof(data));
    CHECK(sf_dma_start_rx(rx, data, sizeof(data)) == SF_OK);
    wait_result = SF_ERR_TIMEOUT;
    CHECK(sf_dma_wait(rx) == SF_ERR_TIMEOUT);
    CHECK(sf_dma_wait(rx) == SF_ERR_INVALID_STATE);
    wait_result = SF_OK;
    CHECK(sf_dma_start_rx(rx, data, sizeof(data)) == SF_OK);
    CHECK(sf_dma_wait(rx) == SF_OK);
    CHECK(memcmp(data, packet, sizeof(packet)) == 0);
    CHECK(sf_dma_release(rx) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_UART1_TX, &other) == SF_ERR_BUSY);
    CHECK(sf_dma_start_rx(tx, data, sizeof(data)) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_tx(tx, NULL, sizeof(data)) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_start_tx(tx, packet, sizeof(data)) == SF_OK);
    CHECK(sf_dma_cancel(tx) == SF_OK);
    CHECK(sf_dma_cancel(tx) == SF_OK);
    CHECK(sf_dma_wait(tx) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_tx(tx, packet, sizeof(data)) == SF_OK);
    CHECK(sf_dma_wait(tx) == SF_OK);
    CHECK(sf_dma_release(tx) == SF_OK);

    /* Whole aligned words, and an even number of them for a ring. */
    uint32_t words[3];
    CHECK(sf_dma_acquire(SF_DMA_PTM1_RX0, &rx) == SF_OK);
    CHECK(sf_dma_start_tx(rx, words, 4) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_rx(rx, words, 6) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_start_rx(rx, (uint8_t *)words + 2, 4) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_rx_async(rx, words, 12, true, record, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_start_rx(rx, words, 12) == SF_OK);
    CHECK(sf_dma_remaining(rx) == 12);
    CHECK(sf_dma_cancel(rx) == SF_OK);
    CHECK(sf_dma_remaining(rx) == 0);
    CHECK(sf_dma_release(rx) == SF_OK);

    /* The audio processor plays from memory and records to it, in words. */
    CHECK(sf_dma_acquire(SF_DMA_AUDPRC_TX0, &tx) == SF_OK);
    CHECK(sf_dma_acquire(SF_DMA_AUDPRC_TX0, &rx) == SF_ERR_BUSY);
    CHECK(sf_dma_start_rx(tx, words, 4) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_tx(tx, words, 6) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_tx_async(tx, words, 12, true, record, NULL) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_acquire(SF_DMA_AUDPRC_RX1, &rx) == SF_OK);
    CHECK(sf_dma_start_tx(rx, words, 4) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_start_rx(rx, words, 8) == SF_OK);
    CHECK(sf_dma_remaining(rx) == 8);
    CHECK(sf_dma_cancel(rx) == SF_OK);
    CHECK(sf_dma_release(rx) == SF_OK);
    CHECK(sf_dma_release(tx) == SF_OK);
}

static void test_copy(void)
{
    /* Leave one slot for the helper so any leaked lease fails the next operation. */
    sf_dma_channel_t held;
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &held) == SF_OK);
    static uint8_t src[65536], dst[65536];
    src[0] = 0x42;
    src[65534] = 0xff;
    CHECK(sf_dma_copy(NULL, src, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst, NULL, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst, src, 0) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst, src, 65536) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst, dst, 1) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst, dst + 1, 2) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst + 1, dst, 2) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy(dst + 2, dst, 2) == SF_OK);
    start_result = SF_ERR_IO;
    CHECK(sf_dma_copy(dst, src, 1) == SF_ERR_IO);
    start_result = SF_OK;
    wait_result = SF_ERR_IO;
    CHECK(sf_dma_copy(dst, src, 1) == SF_ERR_IO);
    wait_result = SF_ERR_TIMEOUT;
    CHECK(sf_dma_copy(dst, src, 1) == SF_ERR_TIMEOUT);
    CHECK(dst[0] == 0);
    wait_result = SF_OK;
    CHECK(sf_dma_copy(dst, src, 65535) == SF_OK);
    CHECK(memcmp(dst, src, 65535) == 0);
    CHECK(sf_dma_release(held) == SF_OK);
}

static sf_dma_event_t events[16];
static unsigned count;

static void record(sf_dma_event_t event, void *user)
{
    CHECK(user == &count && count < 16);
    events[count++] = event;
}

static void interrupt(uint32_t flags)
{
    transfers[4].flags = flags;
    sf_dma_handle_irq(4);
}

static void return_channel(sf_dma_event_t event, void *user)
{
    sf_dma_channel_t *c = user;
    CHECK(event == SF_DMA_DONE && sf_dma_release(*c) == SF_OK);
}

static void test_interrupts(void)
{
    sf_dma_channel_t c;
    uint8_t rx[8];
    CHECK(sf_dma_acquire(SF_DMA_MEMORY, &c) == SF_OK);
    CHECK(sf_dma_copy_async(c, rx, packet, 4, NULL, &count) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy_async(c, rx, rx + 1, 4, record, &count) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_copy_async(c, rx, packet, 4, record, &count) == SF_OK);
    CHECK(sf_dma_wait(c) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_release(c) == SF_ERR_BUSY);
    sf_dma_handle_irq(0);
    sf_dma_handle_irq(9);
    sf_dma_handle_irq(2);
    interrupt(0);
    CHECK(!count && transfers[4].mode == DMA_ONCE);
    interrupt(DMA_TC);
    interrupt(DMA_TC);
    CHECK(count == 1 && events[0] == SF_DMA_DONE && !transfers[4].running);
    CHECK(sf_dma_copy_async(c, rx, packet, 4, return_channel, &c) == SF_OK);
    interrupt(DMA_TC);
    sf_dma_channel_t old = c;
    CHECK(sf_dma_acquire(SF_DMA_UART1_RX, &c) == SF_OK);
    CHECK(sf_dma_release(old) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_cancel(old) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_rx_async(old, rx, 8, true, record, &count) == SF_ERR_INVALID_STATE);
    CHECK(sf_dma_rx_async(c, rx, 7, true, record, &count) == SF_ERR_INVALID_ARG);
    CHECK(sf_dma_rx_async(c, rx, 8, true, record, &count) == SF_OK);
    CHECK(transfers[4].mode == DMA_RING);
    CHECK(sf_dma_remaining(c) == 8);
    for (unsigned i = 0; i < 4; ++i) {
        interrupt(DMA_HT);
        interrupt(DMA_TC);
        CHECK(events[1 + 2 * i] == SF_DMA_HALF && events[2 + 2 * i] == SF_DMA_FULL);
    }
    CHECK(count == 9 && transfers[4].running);
    CHECK(sf_dma_cancel(c) == SF_OK);
    interrupt(DMA_TC);
    CHECK(count == 9 && !transfers[4].running);
    CHECK(sf_dma_rx_async(c, rx, 8, true, record, &count) == SF_OK);
    interrupt(DMA_HT | DMA_TC);
    CHECK(count == 10 && events[9] == SF_DMA_ERROR && !transfers[4].running);
    CHECK(sf_dma_rx_async(c, rx, 8, false, record, &count) == SF_OK);
    interrupt(DMA_TE | DMA_TC);
    CHECK(count == 11 && events[10] == SF_DMA_ERROR && !transfers[4].running);
    CHECK(sf_dma_release(c) == SF_OK);

    CHECK(sf_dma_acquire(SF_DMA_SPI1_TX, &c) == SF_OK);
    start_result = SF_ERR_IO;
    CHECK(sf_dma_tx_async(c, packet, 4, false, record, &count) == SF_ERR_IO);
    interrupt(DMA_TC);
    CHECK(count == 11);
    start_result = SF_OK;
    CHECK(sf_dma_tx_async(c, packet, 4, true, record, &count) == SF_OK);
    interrupt(DMA_TC);
    CHECK(count == 12 && events[11] == SF_DMA_ERROR && !transfers[4].running);
    CHECK(sf_dma_release(c) == SF_OK);
}

static void test_routes(void)
{
    for (unsigned i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
        sf_dma_channel_t rx, tx;
        uint8_t data[sizeof(packet)] = {0};
        CHECK(sf_dma_acquire(requests[i].rx, &rx) == SF_OK);
        CHECK(sf_dma_acquire(requests[i].rx, &tx) == SF_ERR_BUSY);
        CHECK(sf_dma_start_tx(rx, packet, sizeof(packet)) == SF_ERR_INVALID_STATE);
        CHECK(sf_dma_start_rx(rx, data, sizeof(data)) == SF_OK);
        CHECK(sf_dma_wait(rx) == SF_OK);
        CHECK(memcmp(data, packet, sizeof(data)) == 0);

        CHECK(sf_dma_acquire(requests[i].tx, &tx) == SF_OK);
        CHECK(sf_dma_start_rx(tx, data, sizeof(data)) == SF_ERR_INVALID_STATE);
        CHECK(sf_dma_start_tx(tx, packet, sizeof(packet)) == SF_OK);
        CHECK(sf_dma_wait(tx) == SF_OK);

        count = 0;
        CHECK(sf_dma_rx_async(rx, data, sizeof(data), true, record, &count) == SF_OK);
        CHECK(sf_dma_tx_async(tx, packet, sizeof(packet), true, record, &count) == SF_OK);
        CHECK(transfers[4].dst == data && !transfers[4].src && transfers[4].mode == DMA_RING);
        CHECK(transfers[8].src == packet && !transfers[8].dst && transfers[8].mode == DMA_RING);
        for (unsigned channel = 4; channel <= 8; channel += 4) {
            transfers[channel].flags = DMA_HT;
            sf_dma_handle_irq(channel);
            transfers[channel].flags = DMA_TC;
            sf_dma_handle_irq(channel);
            CHECK(transfers[channel].running);
        }
        CHECK(count == 4 && events[0] == SF_DMA_HALF && events[1] == SF_DMA_FULL);
        CHECK(events[2] == SF_DMA_HALF && events[3] == SF_DMA_FULL);
        CHECK(sf_dma_cancel(rx) == SF_OK && sf_dma_cancel(tx) == SF_OK);
        CHECK(sf_dma_release(rx) == SF_OK && sf_dma_release(tx) == SF_OK);
    }
}

int main(void)
{
    test_grants();
    test_pool();
    test_peripherals();
    test_copy();
    test_interrupts();
    test_routes();
    CHECK(!transfers[4].running && !transfers[8].running);
    CHECK(sf_power_holds() == 0);
    return 0;
}
