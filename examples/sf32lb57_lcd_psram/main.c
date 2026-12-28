#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/memory/memory.h"
#include "components/memory/regions.h"
#include "components/mpu/mpu.h"
#include "components/psram/psram.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

extern const uint32_t app_dma_channels;

enum { MIB = 1024 * 1024, CACHED_BYTES = 12 * MIB, BYTES = 1025 };

static bool check_cached(volatile uint32_t *data)
{
    /* Force a round trip to the device, including the last partial line. */
    const size_t words = CACHED_BYTES / sizeof(uint32_t);
    for (size_t i = 0; i < words; ++i) {
        data[i] = 0x5ac319e7u ^ (i * 0x9e3779b9u);
    }
    SCB_CleanInvalidateDCache_by_Addr(data, CACHED_BYTES);
    for (size_t i = 0; i < words; ++i) {
        if (data[i] != (0x5ac319e7u ^ (i * 0x9e3779b9u))) {
            SF_LOGE("psram", "Cached data mismatch at offset %zu", i * sizeof(uint32_t));
            return false;
        }
    }
    return true;
}

static bool check_grants(uintptr_t start, uintptr_t end)
{
    for (unsigned write = 0; write < 2; ++write) {
        if (!sf_mem_dma_accessible((void *)start, end - start, write) ||
            sf_mem_dma_accessible((void *)(start - 1), 2, write) ||
            sf_mem_dma_accessible((void *)(end - 1), 2, write)) {
            return false;
        }
    }
    return !sf_mem_master_accessible(SF_MEM_MASTER_LCDC, (void *)start, 1, false) &&
           !sf_mem_master_accessible(SF_MEM_MASTER_EPIC, (void *)start, 1, true);
}

static void completed(sf_dma_event_t event, void *user)
{
    atomic_uint *irq = user;
    atomic_store(irq, event == SF_DMA_DONE ? __get_IPSR() : UINT32_MAX);
}

static bool copy_back(uint8_t *dst, const uint8_t *src)
{
    sf_dma_channel_t lease;
    atomic_uint irq = 0;
    if (sf_dma_acquire(SF_DMA_MEMORY, &lease) != SF_OK) {
        return false;
    }
    if (sf_dma_copy_async(lease, dst, src, BYTES, completed, &irq) == SF_OK) {
        for (unsigned ms = 0; ms < 100 && !atomic_load(&irq); ++ms) {
            sf_sleep_ms(1);
        }
        sf_dma_cancel(lease);
    }
    unsigned vector = atomic_load(&irq);
    return sf_dma_release(lease) == SF_OK && vector >= 16 + DMAC1_CH1_IRQn &&
           vector <= 16 + DMAC1_CH8_IRQn;
}

static bool check_dma(uint8_t *ram, uint8_t *external, void *cached)
{
    if (sf_dma_copy(ram, cached, BYTES) != SF_ERR_INVALID_ARG ||
        sf_dma_copy(cached, ram, BYTES) != SF_ERR_INVALID_ARG) {
        SF_LOGE("psram", "Cached DMA boundary check failed");
        return false;
    }

    /* Different offsets exercise unaligned transfers in both directions. */
    memset(external + 3, 0, BYTES);
    ram[0] = external[2] = 0xa5;
    ram[BYTES + 1] = external[BYTES + 3] = 0x5a;
    for (unsigned i = 0; i < BYTES; ++i) {
        ram[i + 1] = (uint8_t)(i * 37 + (i >> 8) + 11);
    }
    if (sf_dma_copy(external + 3, ram + 1, BYTES) != SF_OK ||
        memcmp(external + 3, ram + 1, BYTES)) {
        return false;
    }
    memset(ram + 1, 0, BYTES);
    if (!copy_back(ram + 1, external + 3) || memcmp(ram + 1, external + 3, BYTES)) {
        return false;
    }
    for (unsigned i = 0; i < BYTES; ++i) {
        if (ram[i + 1] != (uint8_t)(i * 37 + (i >> 8) + 11)) {
            return false;
        }
    }
    return ram[0] == 0xa5 && ram[BYTES + 1] == 0x5a && external[2] == 0xa5 &&
           external[BYTES + 3] == 0x5a;
}

/* Two distinct write-back pools share a TLSF control. The initial request
 * fits the smaller pool. Growing to 12 MiB forces a move into the larger one. */
static void *grow_cached(uintptr_t split)
{
    sf_mem_stats_t small, large, total;
    uint8_t *block = sf_malloc_caps(65536, SF_MEM_EXTERNAL | SF_MEM_CACHEABLE);
    if (!block || (uintptr_t)block < split || !sf_mem_get_region_stats("scratch", &small) ||
        small.allocations != 1) {
        sf_free(block);
        return NULL;
    }
    memset(block, 0x79, 65536);
    uint8_t *cached = realloc(block, CACHED_BYTES);
    if (!cached) {
        sf_free(block);
        return NULL;
    }
    if ((uintptr_t)cached > split - CACHED_BYTES || !sf_mem_get_region_stats("scratch", &small) ||
        small.allocations || !sf_mem_get_region_stats("external", &large) ||
        large.allocations != 1 || !sf_mem_get_allocator_stats("external", &total) ||
        total.allocations != 1 || total.capacity != small.capacity + large.capacity) {
        free(cached);
        return NULL;
    }
    for (size_t i = 0; i < 65536; ++i) {
        if (cached[i] != 0x79) {
            free(cached);
            return NULL;
        }
    }
    SF_LOGI("psram", "TLSF cross-pool realloc PASS capacity=%zu", total.capacity);
    return cached;
}

int sf_app_main(void)
{
    const sf_psram_info_t *info = sf_psram_info("primary");
    sf_mem_stats_t before, after;
    if (!info || info->size != 16 * MIB || info->controller != 1 || !sf_mpu_ready() ||
        !(SCB->CCR & SCB_CCR_DC_Msk) || !sf_mem_get_stats(&before) ||
        sf_dma_init(app_dma_channels) != SF_OK) {
        SF_LOGE("psram", "Configuration failure");
        return 1;
    }
    SF_LOGI("psram", "%s id=0x%04x clock=%u Hz size=%zu MPU=%zu/%u D-cache on", info->name,
            (unsigned)info->id, (unsigned)info->clock_hz, info->size, sf_mpu_region_count,
            (unsigned)_FLD2VAL(MPU_TYPE_DREGION, MPU->TYPE));

    const uintptr_t tail = info->base + info->size - MIB;
    if (!check_grants(tail, info->base + info->size)) {
        SF_LOGE("psram", "DMA grant failure");
        return 1;
    }
    void *cached = grow_cached(tail - MIB);
    void *named = sf_malloc_from("display", 128);
    void *dma = sf_malloc_dma(128, SF_MEM_EXTERNAL, SF_MEM_MASTER_GPDMA1);
    bool selected = (uintptr_t)named >= tail && (uintptr_t)dma >= tail &&
                    sf_mem_dma_accessible(named, 128, true) &&
                    sf_mem_dma_accessible(dma, 128, true);
    sf_free(dma);
    sf_free(named);
    uint8_t *external = sf_aligned_alloc(64, BYTES + 4, SF_MEM_EXTERNAL | SF_MEM_DMA);
    uint8_t *ram = malloc(BYTES + 2);
    bool ok = selected && cached && external && ram && (uintptr_t)cached >= info->base &&
              (uintptr_t)cached <= tail - CACHED_BYTES && (uintptr_t)external >= tail &&
              (uintptr_t)external - tail <= MIB - (BYTES + 4) && (uintptr_t)external % 64 == 0 &&
              (uintptr_t)ram - info->base >= info->size;
    if (!ok) {
        SF_LOGE("psram", "Heap selection failure");
    } else if (check_cached(cached)) {
        SF_LOGI("psram", "Cached PASS %u MiB full readback", (unsigned)(CACHED_BYTES / MIB));
        ok = check_dma(ram, external, cached);
        if (!ok) {
            SF_LOGE("psram", "GPDMA1 round trip failed");
        }
    } else {
        ok = false;
    }
    sf_free(ram);
    sf_free(external);
    free(cached);
    if (!sf_mem_check() || !sf_mem_get_stats(&after) || after.allocations != before.allocations ||
        after.used_bytes != before.used_bytes || after.free_bytes != before.free_bytes ||
        after.largest_free_block != before.largest_free_block ||
        after.failures != before.failures) {
        SF_LOGE("psram", "Heap recovery failure");
        return 1;
    }
    if (!ok) {
        return 1;
    }
    SF_LOGI("psram", "GPDMA1 polling and IRQ PASS %u bytes each, free=%zu peak=%zu",
            (unsigned)BYTES, after.free_bytes, after.peak_used_bytes);
    return 0;
}
