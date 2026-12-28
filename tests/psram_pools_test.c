/* Exercise the boot sequence with two simulated controllers and the real TLSF heap. */
#include "components/memory/memory.h"
#include "components/mpu/mpu.h"
#include "components/psram/port.h"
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

enum { CACHED = 65536, DMA = 32768, BANK = CACHED + DMA, LARGE = 49152 };
static _Alignas(32) uint8_t sram[32768];
static _Alignas(32) struct {
    uint8_t first[BANK];
    uint8_t gap[64];
    uint8_t second[BANK];
} ram;
static bool map_ready;

static bool start(const sf_psram_config_t *cfg, uint16_t *id)
{
    CHECK(!map_ready && !sf_psram_ready());
    memset((void *)cfg->base, 0, cfg->size);
    *id = 0x100 + cfg->controller;
    return true;
}

const sf_psram_config_t sf_psram_configs[] = {
    {"a", (uintptr_t)ram.first, BANK, 60000000, 1, start},
    {"b", (uintptr_t)ram.second, BANK, 80000000, 2, start},
};
const size_t sf_psram_count = 2;
sf_psram_info_t sf_psram_devices[2];

static bool dma_ready(void)
{
    return sf_psram_ready() && map_ready;
}

const sf_mem_dma_span_t sf_mem_dma_spans[] = {
    {(uintptr_t)(ram.first + CACHED), DMA, true, dma_ready, SF_MEM_MASTER_GPDMA1},
    {(uintptr_t)(ram.second + CACHED), DMA, true, dma_ready, SF_MEM_MASTER_LCDC},
    {0},
};

static void boot(void)
{
    memset(ram.gap, 0xa5, sizeof(ram.gap));
    CHECK(!sf_mem_dma_accessible(ram.first + CACHED, DMA, true));
    CHECK(sf_psram_init() && sf_psram_ready());
    const sf_psram_info_t *a = sf_psram_info("a");
    const sf_psram_info_t *b = sf_psram_info("b");
    CHECK(a && b && a->id == 0x101 && b->id == 0x102);
    CHECK(a->base == (uintptr_t)ram.first && b->base == (uintptr_t)ram.second);

    const uint32_t cached = SF_MEM_EXTERNAL | SF_MEM_CACHEABLE;
    const uint32_t dma = SF_MEM_EXTERNAL | SF_MEM_DMA;
    const sf_mem_region_t pools[] = {
        {sram, sizeof(sram), SF_MEM_INTERNAL, "sram", "local", 0, false},
        {(void *)a->base, a->size - DMA, cached, "a.data", "bulk", 0, false},
        {ram.first + CACHED, DMA, dma, "a.io", "transfer", SF_MEM_MASTER_GPDMA1, true},
        {(void *)b->base, b->size - DMA, cached, "b.data", "bulk", 0, false},
        {ram.second + CACHED, DMA, dma, "b.io", "display", SF_MEM_MASTER_LCDC, true},
    };
    size_t count = sizeof(pools) / sizeof(pools[0]);
    CHECK(!sf_mem_dma_accessible(ram.first + CACHED, DMA, true));
    CHECK(!sf_mem_init(pools, count));

    /* Translate the host banks to 32-bit target windows for MPU validation. */
    const sf_mpu_region_t map[] = {
        {0x20000000, sizeof(sram), SF_MPU_SRAM},     {0x60000000, a->size - DMA, SF_MPU_WRITE_BACK},
        {0x60000000 + CACHED, DMA, SF_MPU_UNCACHED}, {0x70000000, b->size - DMA, SF_MPU_WRITE_BACK},
        {0x70000000 + CACHED, DMA, SF_MPU_UNCACHED},
    };
    map_ready = sf_mpu_validate(map, sizeof(map) / sizeof(map[0]), 8);
    CHECK(map_ready && sf_mem_init(pools, count) && sf_mem_check());
}

static bool fits(const uint8_t *bank, const void *ptr)
{
    size_t size = sf_malloc_usable_size(ptr);
    return size >= LARGE && size <= CACHED && (uintptr_t)ptr - (uintptr_t)bank <= CACHED - size;
}

static void check_shared_pools(void)
{
    sf_mem_stats_t bulk, a, b, local;
    CHECK(sf_mem_get_allocator_stats("bulk", &bulk));
    CHECK(bulk.free_bytes > CACHED && bulk.largest_free_block < CACHED);
    CHECK(!sf_malloc_from("bulk", CACHED));

    /* Too large for internal memory. Each bank can hold exactly one such block. */
    uint8_t *p = sf_malloc(LARGE);
    uint8_t *q = sf_malloc_from("bulk", LARGE);
    CHECK((fits(ram.first, p) && fits(ram.second, q)) ||
          (fits(ram.second, p) && fits(ram.first, q)));
    CHECK(!sf_mem_dma_accessible(p, LARGE, false));
    CHECK(!sf_mem_master_accessible(SF_MEM_MASTER_LCDC, q, LARGE, true));
    memset(p, 0x55, LARGE);
    memset(q, 0xaa, LARGE);
    CHECK(!sf_realloc(p, CACHED) && p[LARGE - 1] == 0x55 && q[0] == 0xaa);
    CHECK(sf_mem_get_allocator_stats("local", &local) && local.failures == 1);
    CHECK(sf_mem_get_allocator_stats("bulk", &bulk) && bulk.allocations == 2);
    CHECK(sf_mem_get_region_stats("a.data", &a) && a.allocations == 1);
    CHECK(sf_mem_get_region_stats("b.data", &b) && b.allocations == 1);
    CHECK(a.capacity + b.capacity == bulk.capacity &&
          a.used_bytes + b.used_bytes == bulk.used_bytes);
    CHECK(a.failures + b.failures == 1);
    /* The remaining general-purpose space cannot silently consume DMA reserves. */
    CHECK(!sf_malloc_caps(18432, SF_MEM_EXTERNAL));
    sf_free(q);
    sf_free(p);
}

static void check_dma(void)
{
    const uint32_t lcd = SF_MEM_MASTER_LCDC;
    CHECK(sf_mem_dma_accessible(ram.first + CACHED, DMA, true));
    CHECK(!sf_mem_dma_accessible(ram.first + CACHED - 1, 2, false));
    CHECK(!sf_mem_dma_accessible(ram.first + BANK - 1, 2, true));
    CHECK(!sf_mem_master_accessible(lcd, ram.second + CACHED, DMA + 1, false));
    CHECK(!sf_malloc_dma(64, SF_MEM_EXTERNAL, SF_MEM_MASTER_EPIC));
    CHECK(!sf_malloc_dma(64, SF_MEM_CACHEABLE, lcd));

    void *tx = sf_malloc_caps(18432, SF_MEM_DMA);
    void *frame = sf_malloc_dma(18432, SF_MEM_EXTERNAL, lcd);
    void *extra = sf_malloc_from("display", 512);
    CHECK(sf_mem_dma_accessible(tx, 18432, false));
    CHECK(!sf_mem_master_accessible(lcd, tx, 18432, true));
    CHECK(sf_mem_master_accessible(lcd, frame, 18432, true));
    CHECK(!sf_mem_dma_accessible(frame, 18432, false));
    CHECK(sf_mem_master_accessible(lcd, extra, 512, false));
    sf_mem_stats_t stats;
    CHECK(sf_mem_get_allocator_stats("display", &stats) && stats.allocations == 2);
    CHECK(sf_mem_get_region_stats("a.io", &stats) && stats.allocations == 1);
    sf_free(extra);
    sf_free(tx);
    sf_free(frame);
}

int main(void)
{
    boot();
    check_shared_pools();
    check_dma();
    sf_mem_stats_t stats;
    CHECK(sf_mem_check() && sf_mem_get_stats(&stats));
    CHECK(!stats.allocations && !stats.used_bytes && stats.free_bytes == stats.capacity);
    for (size_t i = 0; i < sizeof(ram.gap); ++i) {
        CHECK(ram.gap[i] == 0xa5);
    }
    return 0;
}
