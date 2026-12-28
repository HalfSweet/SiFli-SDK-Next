#ifndef SF_MEMORY_H
#define SF_MEMORY_H

#include "components/memory/regions.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SF_MEM_DEFAULT = 0,
    SF_MEM_INTERNAL = 1u << 0,
    SF_MEM_EXTERNAL = 1u << 1,
    SF_MEM_DMA = 1u << 2,
    SF_MEM_CACHEABLE = 1u << 3,
};

typedef struct {
    void *base;
    size_t size;
    uint32_t caps;
    const char *name;      /* Optional unique physical region name. */
    const char *allocator; /* NULL groups unnamed regions with identical policy. */
    uint32_t masters;      /* For SF_MEM_DMA, zero selects the primary DMA engine. */
    bool reserved;         /* DMA only. Require an explicit DMA or named request. */
} sf_mem_region_t;

typedef struct {
    size_t capacity;           /* Initial usable bytes after allocator and pool metadata. */
    size_t free_bytes;         /* Sum of current free block sizes. */
    size_t largest_free_block; /* Raw block size, before alignment and size class rounding. */
    size_t used_bytes;         /* Usable sizes of all live blocks, including rounding. */
    size_t peak_used_bytes;
    size_t allocations; /* Outstanding blocks. */
    size_t failures;    /* See diagnostic scope below. */
} sf_mem_stats_t;

/* Single caller, once before use. The standard application entry does this
 * automatically. Regions must be writable, exclusive and max_align_t aligned.
 * Descriptors are copied. Backing memory and names must outlive the heap.
 * Regions sharing an allocator must agree on caps, masters and reservation.
 * A DMA region must be non-cacheable and writable by every declared master. */
bool sf_mem_init(const sf_mem_region_t *regions, size_t count);

/* Boot or task context only. Zero bytes returns NULL. Try eligible allocators
 * in first appearance order, matching ALL requested capabilities. One block
 * never spans regions. SF_MEM_DMA alone selects the primary DMA. Alignment must be a
 * power of two. Every result is at least max_align_t aligned. */
void *sf_malloc(size_t size);
void *sf_malloc_caps(size_t size, uint32_t caps);
void *sf_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void *sf_calloc(size_t count, size_t size);

/* Select a named allocator exclusively, or require one specific DMA master
 * in addition to caps. sf_malloc_dma adds SF_MEM_DMA implicitly. */
void *sf_malloc_from(const char *allocator, size_t size);
void *sf_malloc_dma(size_t size, uint32_t caps, uint32_t master);

/* Resize stays in the same allocator and may move between its regions.
 * A move preserves standard alignment only. A failed nonzero request leaves
 * the original block intact. Zero frees it. */
void *sf_realloc(void *ptr, size_t size);
void sf_free(void *ptr);
size_t sf_malloc_usable_size(const void *ptr);

/* Diagnostic walks hold the heap mutex. Keep them off time-critical paths.
 * Global failures count rejected nonempty requests under the lock. Allocator
 * failures include misses before fallback. A region counts failed resizes
 * originating there, since new allocations target an entire allocator. */
bool sf_mem_get_stats(sf_mem_stats_t *out);
bool sf_mem_get_region_stats(const char *name, sf_mem_stats_t *out);
bool sf_mem_get_allocator_stats(const char *allocator, sf_mem_stats_t *out);
bool sf_mem_check(void);

#ifdef __cplusplus
}
#endif
#endif
