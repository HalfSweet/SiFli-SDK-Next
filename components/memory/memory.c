#include "components/memory/memory.h"
#include "components/runtime/mutex.h"
#include "tlsf.h"
#include <string.h>

/* Each region starts with its own descriptor. The first region of a group
 * also holds its allocator and TLSF control. Every pool gets a separate
 * sentinel, even when two physical address ranges happen to be adjacent. */
typedef struct allocator allocator_t;
typedef struct region {
    struct region *next;
    allocator_t *allocator;
    const char *name;
    pool_t pool;
    sf_mem_stats_t stats;
} region_t;

struct allocator {
    allocator_t *next;
    sf_mem_region_t policy;
    region_t *regions;
    tlsf_t tlsf;
    size_t largest_pool;
    sf_mem_stats_t stats;
};

static allocator_t *allocators;
static sf_mutex_t mutex;
static sf_mem_stats_t stats;

static bool same_name(const char *a, const char *b)
{
    return a == b || (a && b && !strcmp(a, b));
}

static uint32_t masters(const sf_mem_region_t *region)
{
    if ((region->caps & SF_MEM_DMA) && !region->masters) {
        return SF_MEM_MASTER_GPDMA1;
    }
    return region->masters;
}

static bool same_policy(const sf_mem_region_t *a, const sf_mem_region_t *b)
{
    return a->caps == b->caps && a->reserved == b->reserved && masters(a) == masters(b);
}

static bool valid_region(const sf_mem_region_t *region)
{
    uintptr_t base = (uintptr_t)region->base;
    if (!base || base % _Alignof(max_align_t) || region->size % tlsf_align_size() ||
        region->size > UINTPTR_MAX - base || (region->name && !*region->name) ||
        (region->allocator && !*region->allocator)) {
        return false;
    }
    uint32_t location = region->caps & ~(uint32_t)(SF_MEM_DMA | SF_MEM_CACHEABLE);
    if (location != SF_MEM_INTERNAL && location != SF_MEM_EXTERNAL) {
        return false;
    }
    if (!(region->caps & SF_MEM_DMA)) {
        return !region->masters && !region->reserved;
    }
    if (region->caps & SF_MEM_CACHEABLE) {
        return false;
    }
    for (uint32_t mask = masters(region); mask; mask &= mask - 1) {
        uint32_t master = mask & (0u - mask);
        if (!sf_mem_master_accessible(master, region->base, region->size, true)) {
            return false;
        }
    }
    return true;
}

static bool valid_map(const sf_mem_region_t *regions, size_t count)
{
    uintptr_t table = (uintptr_t)regions;
    if (!regions || !count || count > (UINTPTR_MAX - table) / sizeof(*regions)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const sf_mem_region_t *r = &regions[i];
        uintptr_t start = (uintptr_t)r->base;
        if (!valid_region(r) ||
            (start < table + count * sizeof(*regions) && table < start + r->size)) {
            return false;
        }
        bool first = true;
        for (size_t j = 0; j < i; ++j) {
            const sf_mem_region_t *p = &regions[j];
            uintptr_t prev = (uintptr_t)p->base;
            if ((start < prev + p->size && prev < start + r->size) ||
                (r->name && same_name(r->name, p->name))) {
                return false;
            }
            if (same_name(r->allocator, p->allocator)) {
                if (same_policy(r, p)) {
                    first = false;
                } else if (r->allocator) {
                    return false;
                }
            }
        }
        size_t overhead = sizeof(region_t) + tlsf_pool_overhead();
        if (first) {
            overhead += sizeof(allocator_t) + tlsf_size();
        }
        if (r->size < overhead + tlsf_block_size_min() ||
            r->size - overhead >= tlsf_block_size_max()) {
            return false;
        }
    }
    return true;
}

bool sf_mem_init(const sf_mem_region_t *regions, size_t count)
{
    /* Validate the entire map before letting TLSF write to any region. */
    if (allocators || !valid_map(regions, count) || !sf_mutex_init(&mutex)) {
        return false;
    }
    allocator_t *head = NULL;
    size_t capacity = 0;
    for (size_t i = 0; i < count; ++i) {
        const sf_mem_region_t *r = &regions[i];
        region_t *region = r->base;
        uint8_t *space = (uint8_t *)r->base + sizeof(*region);
        allocator_t **slot = &head;
        while (*slot && !(same_name((*slot)->policy.allocator, r->allocator) &&
                          same_policy(&(*slot)->policy, r))) {
            slot = &(*slot)->next;
        }
        if (!*slot) {
            allocator_t *a = (allocator_t *)space;
            space += sizeof(*a);
            *a = (allocator_t){.policy = *r, .tlsf = tlsf_create(space)};
            if (!a->tlsf) {
                sf_mutex_deinit(&mutex);
                return false;
            }
            space += tlsf_size();
            *slot = a;
        }
        allocator_t *a = *slot;
        size_t bytes = r->size - (size_t)(space - (uint8_t *)r->base);
        *region = (region_t){.next = a->regions,
                             .allocator = a,
                             .name = r->name,
                             .pool = tlsf_add_pool(a->tlsf, space, bytes),
                             .stats.capacity = bytes - tlsf_pool_overhead()};
        if (!region->pool) {
            sf_mutex_deinit(&mutex);
            return false;
        }
        a->regions = region;
        size_t usable = region->stats.capacity;
        if (usable > a->largest_pool) {
            a->largest_pool = usable;
        }
        a->stats.capacity += usable;
        capacity += usable;
    }
    stats.capacity = capacity;
    allocators = head;
    return true;
}

static bool lock_heap(void)
{
    return allocators && sf_mutex_take(&mutex, 60000);
}

/* Lookup is bounded by the region count and never walks individual blocks. */
static region_t *find_region(allocator_t *a, const void *ptr)
{
    for (region_t *r = a->regions; r; r = r->next) {
        if ((uintptr_t)ptr - (uintptr_t)r->pool < r->stats.capacity + tlsf_pool_overhead()) {
            return r;
        }
    }
    return NULL;
}

static region_t *owner(const void *ptr)
{
    for (allocator_t *a = allocators; a; a = a->next) {
        region_t *r = find_region(a, ptr);
        if (r) {
            return r;
        }
    }
    return NULL;
}

static void account(region_t *region, size_t size, bool add)
{
    sf_mem_stats_t *scopes[] = {&region->stats, &region->allocator->stats, &stats};
    for (size_t i = 0; i < sizeof(scopes) / sizeof(scopes[0]); ++i) {
        sf_mem_stats_t *s = scopes[i];
        if (add) {
            ++s->allocations;
            s->used_bytes += size;
            if (s->used_bytes > s->peak_used_bytes) {
                s->peak_used_bytes = s->used_bytes;
            }
        } else {
            --s->allocations;
            s->used_bytes -= size;
        }
    }
}

static bool eligible(const sf_mem_region_t *r, uint32_t caps, uint32_t master, const char *name)
{
    if (name) {
        return same_name(r->allocator, name);
    }
    if ((r->caps & caps) != caps) {
        return false;
    }
    return (caps & SF_MEM_DMA) ? (masters(r) & master) != 0 : !r->reserved;
}

static void *allocate(size_t alignment, size_t count, size_t size, uint32_t caps, uint32_t master,
                      const char *name)
{
    if (!count || !size || !lock_heap()) {
        return NULL;
    }
    void *ptr = NULL;
    if (alignment && !(alignment & (alignment - 1)) && count <= SIZE_MAX / size) {
        size *= count;
        if (alignment < _Alignof(max_align_t)) {
            alignment = _Alignof(max_align_t);
        }
        for (allocator_t *a = allocators; a; a = a->next) {
            if (!eligible(&a->policy, caps, master, name)) {
                continue;
            }
            if (size <= a->largest_pool && alignment <= a->largest_pool) {
                ptr = tlsf_memalign(a->tlsf, alignment, size);
            }
            if (ptr) {
                account(find_region(a, ptr), tlsf_block_size(ptr), true);
                break;
            }
            ++a->stats.failures;
        }
    }
    if (!ptr) {
        ++stats.failures;
    }
    sf_mutex_give(&mutex);
    return ptr;
}

void *sf_malloc(size_t size)
{
    return sf_malloc_caps(size, SF_MEM_DEFAULT);
}

void *sf_malloc_caps(size_t size, uint32_t caps)
{
    return sf_aligned_alloc(_Alignof(max_align_t), size, caps);
}

void *sf_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    return allocate(alignment, 1, size, caps, SF_MEM_MASTER_GPDMA1, NULL);
}

void *sf_malloc_from(const char *allocator, size_t size)
{
    return allocator ? allocate(_Alignof(max_align_t), 1, size, 0, 0, allocator) : NULL;
}

void *sf_malloc_dma(size_t size, uint32_t caps, uint32_t master)
{
    if (!master || (master & (master - 1))) {
        return NULL;
    }
    return allocate(_Alignof(max_align_t), 1, size, caps | SF_MEM_DMA, master, NULL);
}

void *sf_calloc(size_t count, size_t size)
{
    void *ptr = allocate(_Alignof(max_align_t), count, size, SF_MEM_DEFAULT, 0, NULL);
    if (ptr) {
        memset(ptr, 0, count * size);
    }
    return ptr;
}

void *sf_realloc(void *ptr, size_t size)
{
    if (!ptr) {
        return sf_malloc(size);
    }
    if (!size) {
        sf_free(ptr);
        return NULL;
    }
    if (!lock_heap()) {
        return NULL;
    }
    region_t *region = owner(ptr);
    void *result = NULL;
    if (region) {
        allocator_t *a = region->allocator;
        size_t old = tlsf_block_size(ptr);
        if (size <= a->largest_pool) {
            result = tlsf_realloc(a->tlsf, ptr, size);
        }
        if (result) {
            account(region, old, false);
            account(find_region(a, result), tlsf_block_size(result), true);
        } else {
            ++region->stats.failures;
            ++a->stats.failures;
        }
    }
    if (!result) {
        ++stats.failures;
    }
    sf_mutex_give(&mutex);
    return result;
}

void sf_free(void *ptr)
{
    if (!ptr) {
        return;
    }
    /* A void free cannot report a lock failure. Never silently lose a block
     * when called from an ISR or another unsupported context. */
    if (!lock_heap()) {
        __builtin_trap();
    }
    region_t *region = owner(ptr);
    if (!region) {
        __builtin_trap();
    }
    account(region, tlsf_block_size(ptr), false);
    tlsf_free(region->allocator->tlsf, ptr);
    sf_mutex_give(&mutex);
}

size_t sf_malloc_usable_size(const void *ptr)
{
    if (!ptr || !lock_heap()) {
        return 0;
    }
    size_t size = owner(ptr) ? tlsf_block_size((void *)ptr) : 0;
    sf_mutex_give(&mutex);
    return size;
}

static void count_free(void *ptr, size_t size, int used, void *user)
{
    (void)ptr;
    sf_mem_stats_t *out = user;
    if (!used) {
        out->free_bytes += size;
        if (size > out->largest_free_block) {
            out->largest_free_block = size;
        }
    }
}

static bool get_stats(const char *allocator, const char *region, sf_mem_stats_t *out)
{
    if (!out || !lock_heap()) {
        return false;
    }
    bool found = !allocator && !region;
    if (found) {
        *out = stats;
    }
    for (allocator_t *a = allocators; a; a = a->next) {
        if (allocator) {
            if (!same_name(a->policy.allocator, allocator)) {
                continue;
            }
            *out = a->stats;
            found = true;
        }
        for (region_t *r = a->regions; r; r = r->next) {
            if (region) {
                if (!same_name(r->name, region)) {
                    continue;
                }
                *out = r->stats;
                found = true;
            }
            tlsf_walk_pool(r->pool, count_free, out);
        }
    }
    sf_mutex_give(&mutex);
    return found;
}

bool sf_mem_get_stats(sf_mem_stats_t *out)
{
    return get_stats(NULL, NULL, out);
}

bool sf_mem_get_region_stats(const char *name, sf_mem_stats_t *out)
{
    return name && get_stats(NULL, name, out);
}

bool sf_mem_get_allocator_stats(const char *allocator, sf_mem_stats_t *out)
{
    return allocator && get_stats(allocator, NULL, out);
}

bool sf_mem_check(void)
{
    if (!lock_heap()) {
        return false;
    }
    bool ok = true;
    for (allocator_t *a = allocators; ok && a; a = a->next) {
        ok = tlsf_check(a->tlsf) == 0;
        for (region_t *r = a->regions; ok && r; r = r->next) {
            ok = tlsf_check_pool(r->pool) == 0;
        }
    }
    sf_mutex_give(&mutex);
    return ok;
}
