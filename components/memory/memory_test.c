/* Exercise the real heap against SRAM and two simulated PSRAM banks. */
#include "components/memory/memory.h"
#include "components/memory/regions.h"
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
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

enum { REGION_SIZE = 65536, ALIGNMENT = _Alignof(max_align_t) };
static _Alignas(max_align_t) uint8_t first[REGION_SIZE], second[REGION_SIZE];
/* Each bank has a cacheable first half and a reserved DMA window. */
static _Alignas(max_align_t) uint8_t bank_a[2 * REGION_SIZE], bank_b[2 * REGION_SIZE];
#define DMA_A (bank_a + REGION_SIZE)
#define DMA_B (bank_b + REGION_SIZE)
const sf_mem_dma_span_t sf_mem_dma_spans[] = {
    {.base = (uintptr_t)first, .size = sizeof(first), .writable = true},
    {.base = (uintptr_t)DMA_A,
     .size = REGION_SIZE,
     .writable = true,
     .masters = SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_EPIC},
    {.base = (uintptr_t)DMA_B,
     .size = REGION_SIZE,
     .writable = true,
     .masters = SF_MEM_MASTER_LCDC},
    {0},
};
static const sf_mem_region_t regions[] = {
    {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL | SF_MEM_DMA},
    {.base = second, .size = REGION_SIZE / 2, .caps = SF_MEM_EXTERNAL, .name = "low"},
    {.base = bank_a,
     .size = REGION_SIZE,
     .caps = SF_MEM_EXTERNAL | SF_MEM_CACHEABLE,
     .name = "a",
     .allocator = "pixels"},
    {.base = DMA_A,
     .size = REGION_SIZE,
     .caps = SF_MEM_EXTERNAL | SF_MEM_DMA,
     .name = "a.dma",
     .allocator = "bounce",
     .masters = SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_EPIC,
     .reserved = true},
    {.base = bank_b,
     .size = REGION_SIZE,
     .caps = SF_MEM_EXTERNAL | SF_MEM_CACHEABLE,
     .name = "b",
     .allocator = "pixels"},
    {.base = DMA_B,
     .size = REGION_SIZE,
     .caps = SF_MEM_EXTERNAL | SF_MEM_DMA,
     .name = "b.dma",
     .allocator = "display",
     .masters = SF_MEM_MASTER_LCDC,
     .reserved = true},
    {.base = second + REGION_SIZE / 2,
     .size = REGION_SIZE / 2,
     .caps = SF_MEM_EXTERNAL,
     .name = "high"},
};
enum { REGION_COUNT = sizeof(regions) / sizeof(regions[0]) };
static sf_mem_stats_t initial;

static sf_mem_stats_t stats(void)
{
    sf_mem_stats_t s;
    CHECK(sf_mem_get_stats(&s));
    CHECK(s.capacity &&
          s.capacity <= sizeof(first) + sizeof(second) + sizeof(bank_a) + sizeof(bank_b));
    CHECK(s.largest_free_block <= s.free_bytes && s.free_bytes <= s.capacity);
    CHECK(s.used_bytes <= s.peak_used_bytes && s.peak_used_bytes <= s.capacity);
    return s;
}

static void check_empty(void)
{
    CHECK(sf_mem_check());
    sf_mem_stats_t s = stats();
    CHECK(!s.allocations && !s.used_bytes);
    CHECK(s.capacity == initial.capacity && s.free_bytes == initial.free_bytes);
    CHECK(s.largest_free_block == initial.largest_free_block);
}

static void check_block(const void *ptr, size_t size, const uint8_t *region)
{
    CHECK(ptr && (uintptr_t)ptr % ALIGNMENT == 0);
    size_t usable = sf_malloc_usable_size(ptr);
    CHECK(usable >= size && usable <= REGION_SIZE);
    CHECK((uintptr_t)ptr - (uintptr_t)region <= REGION_SIZE - usable);
}

static void check_bytes(const uint8_t *ptr, size_t size, uint8_t byte)
{
    for (size_t i = 0; i < size; ++i) {
        CHECK(ptr[i] == byte);
    }
}

static void test_init(void)
{
    CHECK(!sf_mem_init(NULL, 1));
    CHECK(!sf_mem_init(regions, 0));
    CHECK(!sf_mem_init(regions, SIZE_MAX));
    const sf_mem_region_t invalid[] = {
        {.base = NULL, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL},
        {.base = first, .size = 0, .caps = SF_MEM_INTERNAL},
        {.base = first, .size = ALIGNMENT, .caps = SF_MEM_INTERNAL},
        {.base = first + 1, .size = REGION_SIZE / 2, .caps = SF_MEM_INTERNAL},
        {.base = (void *)(UINTPTR_MAX - (ALIGNMENT - 1)),
         .size = REGION_SIZE,
         .caps = SF_MEM_INTERNAL},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_DEFAULT},
        {.base = second, .size = REGION_SIZE, .caps = SF_MEM_EXTERNAL | SF_MEM_DMA},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_DMA},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL | SF_MEM_EXTERNAL},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL | (UINT32_C(1) << 31)},
        {.base = first,
         .size = REGION_SIZE,
         .caps = SF_MEM_INTERNAL | SF_MEM_DMA | SF_MEM_CACHEABLE},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL, .reserved = true},
        {.base = first,
         .size = REGION_SIZE,
         .caps = SF_MEM_INTERNAL,
         .masters = SF_MEM_MASTER_LCDC},
        {.base = first,
         .size = REGION_SIZE,
         .caps = SF_MEM_INTERNAL | SF_MEM_DMA,
         .masters = SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_LCDC},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL, .name = ""},
        {.base = first, .size = REGION_SIZE, .caps = SF_MEM_INTERNAL, .allocator = ""},
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        CHECK(!sf_mem_init(&invalid[i], 1));
    }
    /* No pool metadata is written until the complete map has passed. */
    memset(first, 0x42, sizeof(first));
    sf_mem_region_t pair[] = {regions[0], regions[1]};
    pair[1].base = first + REGION_SIZE / 2;
    pair[1].size = REGION_SIZE / 2;
    CHECK(!sf_mem_init(pair, 2));
    pair[1] = regions[1];
    pair[0].name = pair[1].name = "duplicate";
    CHECK(!sf_mem_init(pair, 2));
    pair[0].name = pair[1].name = NULL;
    pair[0].allocator = pair[1].allocator = "incompatible";
    CHECK(!sf_mem_init(pair, 2));
    check_bytes(first, REGION_SIZE, 0x42);

    pair[0] = regions[3];
    pair[1] = regions[5];
    pair[1].allocator = pair[0].allocator;
    CHECK(!sf_mem_init(pair, 2)); /* Different masters. */
    pair[1].base = DMA_A + REGION_SIZE / 2;
    pair[1].size = pair[0].size = REGION_SIZE / 2;
    pair[1].masters = pair[0].masters;
    pair[1].reserved = false;
    CHECK(!sf_mem_init(pair, 2)); /* Different reservation. */
    pair[1].reserved = true;
    pair[1].size = ALIGNMENT;
    CHECK(!sf_mem_init(pair, 2)); /* Secondary pool still needs metadata. */
    CHECK(!sf_malloc(1));
    memset(first, 0xa5, sizeof(first));
    memset(second, 0x5a, sizeof(second));
    memset(bank_a, 0x39, sizeof(bank_a));
    memset(bank_b, 0xc0, sizeof(bank_b));
    sf_mem_region_t descriptors[REGION_COUNT];
    memcpy(descriptors, regions, sizeof(regions));
    CHECK(sf_mem_init(descriptors, REGION_COUNT));
    memset(descriptors, 0, sizeof(descriptors));
    CHECK(!sf_mem_get_stats(NULL));
    initial = stats();
    CHECK(initial.free_bytes > REGION_SIZE && initial.largest_free_block <= REGION_SIZE);
    check_empty();
}

static void test_bounds(void)
{
    sf_free(NULL);
    CHECK(sf_malloc_usable_size(NULL) == 0);
    CHECK(!sf_malloc(0) && !sf_malloc_caps(0, SF_MEM_DMA));
    CHECK(!sf_calloc(0, 1) && !sf_calloc(1, 0));
    CHECK(!sf_realloc(NULL, 0) && !sf_aligned_alloc(64, 0, SF_MEM_DEFAULT));
    CHECK(!sf_malloc(SIZE_MAX));
    CHECK(!sf_calloc(SIZE_MAX / 2 + 2, 2)); /* Would wrap to two bytes. */
    CHECK(!sf_aligned_alloc(64, SIZE_MAX - 31, SF_MEM_DEFAULT));
    CHECK(!sf_aligned_alloc(SIZE_MAX / 2 + 1, 64, SF_MEM_DEFAULT));
    CHECK(!sf_aligned_alloc(0, 32, SF_MEM_DEFAULT));
    CHECK(!sf_aligned_alloc(24, 48, SF_MEM_DEFAULT));
    CHECK(!sf_malloc_caps(1, SF_MEM_CACHEABLE | SF_MEM_DMA));
    CHECK(!sf_malloc_caps(1, SF_MEM_INTERNAL | SF_MEM_EXTERNAL));
    CHECK(!sf_malloc_caps(1, UINT32_C(1) << 31));
    check_empty();
}

static void test_allocations(void)
{
    uint8_t *zero = sf_calloc(13, 17);
    CHECK(zero && (uintptr_t)zero % ALIGNMENT == 0);
    check_bytes(zero, 13 * 17, 0);
    uint8_t *dma = sf_malloc_caps(257, SF_MEM_INTERNAL | SF_MEM_DMA);
    check_block(dma, 257, first);
    memset(dma, 0xc5, 257);
    uint8_t *p = sf_aligned_alloc(256, 113, SF_MEM_EXTERNAL);
    check_block(p, 113, second);
    CHECK((uintptr_t)p % 256 == 0);
    memset(p, 0x72, 113);
    CHECK(!sf_mem_init(regions, 2));
    sf_mem_stats_t live = stats();
    CHECK(live.allocations == 3 && live.used_bytes >= 13 * 17 + 257 + 113);
    CHECK(live.free_bytes < initial.free_bytes && sf_mem_check());

    p = sf_realloc(p, 8193);
    check_block(p, 8193, second);
    check_bytes(p, 113, 0x72);
    memset(p, 0x33, 8193);
    sf_mem_stats_t grown = stats();
    CHECK(grown.allocations == 3 && grown.used_bytes > live.used_bytes);
    CHECK(!sf_realloc(p, SIZE_MAX));
    /* Adjacent pools with the same implicit allocator still have independent
     * sentinels. Even their combined free space cannot grow this block. */
    CHECK(!sf_realloc(p, REGION_SIZE / 2));
    CHECK(!sf_realloc(p, REGION_SIZE * 2));
    check_bytes(p, 8193, 0x33);
    CHECK(stats().allocations == 3);
    p = sf_realloc(p, 31);
    check_block(p, 31, second);
    check_bytes(p, 31, 0x33);
    CHECK(!sf_realloc(p, 0));
    CHECK(stats().allocations == 2);
    check_bytes(dma, 257, 0xc5);
    check_bytes(zero, 13 * 17, 0);
    sf_free(zero);
    sf_free(dma);
    p = sf_realloc(NULL, 19);
    CHECK(p && (uintptr_t)p % ALIGNMENT == 0 && sf_malloc_usable_size(p) >= 19);
    sf_free(p);
    CHECK(stats().peak_used_bytes >= grown.peak_used_bytes);
    check_empty();
}

static void test_fragmentation(void)
{
    enum { UNIT = 1024, LIMIT = REGION_SIZE / UNIT };
    uint8_t *blocks[LIMIT];
    size_t count = 0;
    size_t failures = stats().failures;
    while (count < LIMIT) {
        uint8_t *p = sf_malloc_caps(UNIT, SF_MEM_INTERNAL | SF_MEM_DMA);
        if (!p) {
            break;
        }
        check_block(p, UNIT, first);
        memset(p, (int)count, UNIT);
        blocks[count++] = p;
    }
    CHECK(count > 16 && count < LIMIT);
    CHECK(stats().failures > failures && stats().allocations == count);
    for (size_t i = 1; i < count; i += 2) {
        sf_free(blocks[i]);
    }
    /* Enough free bytes, but no large contiguous DMA block. An unconstrained
     * allocation of the same size can still use the external pool. */
    CHECK(sf_mem_check() && !sf_malloc_caps(8 * UNIT, SF_MEM_INTERNAL | SF_MEM_DMA));
    CHECK(!sf_realloc(blocks[0], 8 * UNIT));
    void *fallback = sf_malloc_caps(8 * UNIT, SF_MEM_DMA);
    check_block(fallback, 8 * UNIT, DMA_A);
    sf_free(fallback);
    void *other = sf_malloc(8 * UNIT);
    check_block(other, 8 * UNIT, second);
    void *small = sf_malloc_caps(UNIT / 2, SF_MEM_INTERNAL);
    check_block(small, UNIT / 2, first);
    memset(small, 0xff, UNIT / 2);
    for (size_t i = 0; i < count; i += 2) {
        check_bytes(blocks[i], UNIT, (uint8_t)i);
        sf_free(blocks[i]);
    }
    sf_free(small);
    sf_free(other);
    check_empty();
}

static sf_mem_stats_t region_stats(const char *name)
{
    sf_mem_stats_t s;
    CHECK(sf_mem_get_region_stats(name, &s));
    return s;
}

static sf_mem_stats_t allocator_stats(const char *name)
{
    sf_mem_stats_t s;
    CHECK(sf_mem_get_allocator_stats(name, &s));
    return s;
}

static void test_shared_allocator(void)
{
    sf_mem_stats_t a = region_stats("a");
    sf_mem_stats_t b = region_stats("b");
    sf_mem_stats_t pixels = allocator_stats("pixels");
    /* Only the first region pays for the TLSF control, in both implicit
     * and named allocators. */
    CHECK(region_stats("high").capacity > region_stats("low").capacity);
    CHECK(b.capacity > a.capacity);
    CHECK(pixels.capacity == a.capacity + b.capacity);
    CHECK(pixels.largest_free_block == b.capacity);
    CHECK(pixels.free_bytes == pixels.capacity && pixels.capacity > REGION_SIZE);
    CHECK(!sf_malloc_from("pixels", REGION_SIZE));
    CHECK(!sf_malloc_from(NULL, 8) && !sf_malloc_from("missing", 8));
    CHECK(!sf_mem_get_allocator_stats("a", &pixels) && !sf_mem_get_region_stats("pixels", &a));
    CHECK(!sf_mem_get_allocator_stats(NULL, &pixels) && !sf_mem_get_region_stats(NULL, &a));
    CHECK(!sf_mem_get_allocator_stats("pixels", NULL) && !sf_mem_get_region_stats("a", NULL));

    enum { UNIT = 4096, LIMIT = REGION_SIZE / UNIT };
    uint8_t *left[LIMIT], *right[LIMIT];
    size_t na = 0, nb = 0;
    for (;;) {
        uint8_t *p = sf_malloc_from("pixels", UNIT);
        if (!p) {
            break;
        }
        if ((uintptr_t)p - (uintptr_t)bank_a < REGION_SIZE) {
            check_block(p, UNIT, bank_a);
            CHECK(na < LIMIT);
            left[na++] = p;
        } else {
            check_block(p, UNIT, bank_b);
            CHECK(nb < LIMIT);
            right[nb++] = p;
        }
        memset(p, 0x73, UNIT);
    }
    CHECK(na > 8 && nb > 8 && sf_mem_check());
    CHECK(region_stats("a").allocations == na && region_stats("b").allocations == nb);
    pixels = allocator_stats("pixels");
    CHECK(pixels.allocations == na + nb && stats().used_bytes == pixels.used_bytes);
    CHECK(pixels.used_bytes == region_stats("a").used_bytes + region_stats("b").used_bytes);
    /* Fragment both pools. Neither can satisfy this request even with more
     * than enough free memory in aggregate. */
    for (size_t i = 1; i < na; i += 2) {
        sf_free(left[i]);
    }
    for (size_t i = 1; i < nb; i += 2) {
        sf_free(right[i]);
    }
    pixels = allocator_stats("pixels");
    CHECK(pixels.free_bytes > 4 * UNIT && pixels.largest_free_block < 4 * UNIT);
    CHECK(!sf_malloc_caps(4 * UNIT, SF_MEM_CACHEABLE));
    CHECK(!sf_realloc(left[0], 4 * UNIT));
    CHECK(region_stats("a").failures == a.failures + 1);
    CHECK(allocator_stats("pixels").failures == pixels.failures + 2);
    check_bytes(left[0], UNIT, 0x73);
    /* Make room only in bank B. A moving resize must transfer ownership,
     * preserve contents and leave the allocator's live block count intact. */
    for (size_t i = 0; i < nb; i += 2) {
        sf_free(right[i]);
    }
    a = region_stats("a");
    uint8_t *moved = sf_realloc(left[0], 4 * UNIT);
    check_block(moved, 4 * UNIT, bank_b);
    check_bytes(moved, UNIT, 0x73);
    CHECK(region_stats("a").allocations == a.allocations - 1);
    CHECK(region_stats("b").allocations == 1);
    CHECK(allocator_stats("pixels").allocations == a.allocations);
    CHECK(allocator_stats("pixels").peak_used_bytes == pixels.peak_used_bytes);
    CHECK(!sf_realloc(moved, SIZE_MAX));
    check_bytes(moved, UNIT, 0x73);
    sf_free(moved);
    for (size_t i = 2; i < na; i += 2) {
        check_bytes(left[i], UNIT, 0x73);
        sf_free(left[i]);
    }
    CHECK(allocator_stats("pixels").free_bytes == pixels.capacity);
    check_empty();
}

static void test_reservations(void)
{
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_EPIC, DMA_A - 1, 2, true));
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_EPIC, DMA_A + REGION_SIZE - 1, 2, true));
    CHECK(sf_mem_master_accessible(SF_MEM_MASTER_EPIC, DMA_A, REGION_SIZE, true));
    CHECK(!sf_mem_dma_accessible(DMA_B, 1, true));
    CHECK(!sf_malloc_dma(64, 0, 0));
    CHECK(!sf_malloc_dma(64, 0, SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_EPIC));
    CHECK(!sf_malloc_dma(64, SF_MEM_INTERNAL, SF_MEM_MASTER_LCDC));
    CHECK(!sf_malloc_dma(64, SF_MEM_CACHEABLE, SF_MEM_MASTER_EPIC));

    /* Even full ordinary allocators must leave both DMA windows untouched. */
    enum { UNIT = 8192, LIMIT = REGION_COUNT * REGION_SIZE / UNIT };
    void *blocks[LIMIT];
    size_t count = 0;
    while (count < LIMIT && (blocks[count] = sf_malloc(UNIT))) {
        ++count;
    }
    CHECK(count && count < LIMIT);
    CHECK(!sf_malloc_caps(UNIT, SF_MEM_EXTERNAL) && !sf_calloc(1, UNIT));
    CHECK(!allocator_stats("bounce").allocations && !allocator_stats("display").allocations);
    void *copy = sf_malloc_caps(UNIT, SF_MEM_EXTERNAL | SF_MEM_DMA);
    void *blit = sf_malloc_dma(UNIT, SF_MEM_EXTERNAL, SF_MEM_MASTER_EPIC);
    void *lcd = sf_malloc_dma(UNIT, 0, SF_MEM_MASTER_LCDC);
    void *named = sf_malloc_from("display", UNIT);
    check_block(copy, UNIT, DMA_A);
    check_block(blit, UNIT, DMA_A);
    check_block(lcd, UNIT, DMA_B);
    check_block(named, UNIT, DMA_B);
    CHECK(region_stats("a.dma").allocations == 2 && region_stats("b.dma").allocations == 2);
    sf_free(copy);
    sf_free(blit);
    sf_free(lcd);
    sf_free(named);
    while (count) {
        sf_free(blocks[--count]);
    }
    check_empty();
}

enum { WORKERS = 4, SLOTS = 8 };
static atomic_uint ready;

static void *stress(void *arg)
{
    unsigned id = *(unsigned *)arg;
    uint32_t caps = id % 2 ? SF_MEM_DMA : SF_MEM_EXTERNAL;
    const uint8_t *region = id % 2 ? first : second;
    uint8_t *blocks[SLOTS] = {0};
    size_t sizes[SLOTS] = {0};
    uint32_t state = id + 1;
    atomic_fetch_add(&ready, 1);
    while (atomic_load(&ready) < WORKERS) {
        sched_yield();
    }
    for (unsigned step = 0; step < 2000; ++step) {
        state = state * UINT32_C(1664525) + UINT32_C(1013904223);
        unsigned i = (state >> 16) % SLOTS;
        uint8_t marker = (uint8_t)(id * SLOTS + i + 1);
        size_t n = 1 + state % 383;
        if (blocks[i]) {
            check_bytes(blocks[i], sizes[i], marker);
            if (state & (1u << 31)) {
                sf_free(blocks[i]);
                blocks[i] = NULL;
                continue;
            }
            blocks[i] = sf_realloc(blocks[i], n);
            check_block(blocks[i], n, region);
            check_bytes(blocks[i], sizes[i] < n ? sizes[i] : n, marker);
        } else {
            blocks[i] = sf_aligned_alloc(64, n, caps);
            check_block(blocks[i], n, region);
            CHECK((uintptr_t)blocks[i] % 64 == 0);
        }
        memset(blocks[i], marker, n);
        sizes[i] = n;
        if (step % 127 == 0) {
            CHECK(sf_mem_check() && stats().allocations > 0);
        }
    }
    for (unsigned i = 0; i < SLOTS; ++i) {
        sf_free(blocks[i]);
    }
    return NULL;
}

static void test_concurrency(void)
{
    pthread_t workers[WORKERS];
    unsigned ids[WORKERS];
    size_t failures = stats().failures;
    for (unsigned i = 0; i < WORKERS; ++i) {
        ids[i] = i;
        CHECK(pthread_create(&workers[i], NULL, stress, &ids[i]) == 0);
    }
    for (unsigned i = 0; i < WORKERS; ++i) {
        CHECK(pthread_join(workers[i], NULL) == 0);
    }
    CHECK(stats().failures == failures);
    check_empty();
}

int main(void)
{
    test_init();
    test_bounds();
    test_allocations();
    test_fragmentation();
    test_shared_allocator();
    test_reservations();
    test_concurrency();
    return 0;
}
