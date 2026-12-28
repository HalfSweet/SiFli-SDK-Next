#define _DEFAULT_SOURCE 1
#include "components/dma/dma.h"
#include "components/log/log.h"
#include "components/memory/memory.h"
#include "components/runtime/api.h"
#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

extern const uint32_t app_dma_channels;

static bool check_libc(void)
{
    /* Force a move while a second live allocation blocks in-place growth. */
    uint8_t *p = calloc(13, 17);
    void *guard = malloc(128);
    if (!p || !guard || malloc_usable_size(p) < 221 || (uintptr_t)p % _Alignof(max_align_t)) {
        return false;
    }
    for (unsigned i = 0; i < 221; ++i) {
        if (p[i]) {
            return false;
        }
        p[i] = (uint8_t)i;
    }
    sf_mem_stats_t stats;
    if (!sf_mem_get_stats(&stats) || stats.allocations != 2 ||
        mallinfo().uordblks != stats.used_bytes) {
        return false;
    }
    p = realloc(p, 4096);
    if (!p || (uintptr_t)p % _Alignof(max_align_t)) {
        return false;
    }
    errno = 0;
    if (realloc(p, 65536) || errno != ENOMEM) {
        return false;
    }
    for (unsigned i = 0; i < 221; ++i) {
        if (p[i] != i) {
            return false;
        }
    }
    sf_free(p);
    free(guard);
    void *aligned = aligned_alloc(64, 256);
    void *other = NULL;
    if (!aligned || (uintptr_t)aligned % 64 || posix_memalign(&other, 128, 31) || !other ||
        (uintptr_t)other % 128) {
        return false;
    }
    errno = EDOM;
    free(aligned);
    sf_free(other);
    if (errno != EDOM || !sf_mem_check()) {
        return false;
    }

    /* Both paths release the old block exactly once. */
    void *a = malloc(13);
    void *b = malloc(17);
    if (!a || !b || reallocf(a, 0) || reallocf(b, 65536) || errno != ENOMEM) {
        return false;
    }
    return sf_mem_get_stats(&stats) && !stats.allocations && sf_mem_check();
}

static bool check_dma(void)
{
    enum { BYTES = 1025 };
    uint8_t *src = sf_aligned_alloc(64, BYTES, SF_MEM_DMA);
    uint8_t *dst = sf_malloc_caps(BYTES, SF_MEM_INTERNAL | SF_MEM_DMA);
    if (!src || !dst || (uintptr_t)src % 64 || sf_dma_init(app_dma_channels) != SF_OK) {
        return false;
    }
    for (unsigned i = 0; i < BYTES; ++i) {
        src[i] = (uint8_t)(37 * i + 11);
        dst[i] = 0;
    }
    bool ok = sf_dma_copy(dst, src, BYTES) == SF_OK && !memcmp(src, dst, BYTES);
    free(src);
    sf_free(dst);
    return ok;
}

int sf_app_main(void)
{
    sf_mem_stats_t before, after;
    if (!sf_mem_get_stats(&before) || before.allocations || sf_malloc_caps(1, SF_MEM_EXTERNAL)) {
        sf_log_write("Unexpected heap configuration\n");
        return 1;
    }
    if (!check_libc()) {
        sf_log_write("Picolibc allocation failure\n");
        return 2;
    }
    sf_log_write("TLSF Picolibc PASS\n");
    if (!check_dma()) {
        sf_log_write("DMA buffer failure\n");
        return 3;
    }
    sf_log_write("TLSF GPDMA1 PASS 1025 bytes\n");
    if (!sf_mem_check() || !sf_mem_get_stats(&after) || after.allocations || after.used_bytes ||
        after.free_bytes != before.capacity ||
        after.largest_free_block != before.largest_free_block ||
        after.failures != before.failures + 3) {
        sf_log_write("Heap recovery failure\n");
        return 4;
    }
    SF_LOGI("memory", "TLSF PASS capacity=%u free=%u largest=%u peak=%u live=%u",
            (unsigned)after.capacity, (unsigned)after.free_bytes,
            (unsigned)after.largest_free_block, (unsigned)after.peak_used_bytes,
            (unsigned)after.allocations);
    return 0;
}
