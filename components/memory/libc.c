/* Linked only into firmware that selects the SDK heap. Picolibc's reallocarray,
 * valloc and pvalloc already call the public entry points below. */
#include "components/memory/memory.h"
#include <errno.h>
#include <malloc.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

static void *allocation_result(void *ptr, bool nonempty)
{
    if (!ptr && nonempty) {
        errno = ENOMEM;
    }
    return ptr;
}

void *malloc(size_t size)
{
    return allocation_result(sf_malloc(size), size != 0);
}

void *calloc(size_t count, size_t size)
{
    /* sf_calloc checks for multiplication overflow. Avoid multiplying again. */
    return allocation_result(sf_calloc(count, size), count && size);
}

void *realloc(void *ptr, size_t size)
{
    return allocation_result(sf_realloc(ptr, size), size != 0);
}

/* The Picolibc helper calls free after every NULL result, including a
 * resize to zero. sf_realloc already released that block in the zero case. */
void *reallocf(void *ptr, size_t size)
{
    void *result = sf_realloc(ptr, size);
    if (!result && size) {
        sf_free(ptr);
        errno = ENOMEM;
    }
    return result;
}

void free(void *ptr)
{
    int saved = errno;
    sf_free(ptr);
    errno = saved;
}

/* Picolibc defines cfree in the same archive member as its own free. */
void cfree(void *ptr)
{
    free(ptr);
}

static bool valid_alignment(size_t alignment)
{
    return alignment && !(alignment & (alignment - 1));
}

static void *allocate_aligned(size_t alignment, size_t size)
{
    if (alignment <= _Alignof(max_align_t)) {
        return sf_malloc(size);
    }
    return sf_aligned_alloc(alignment, size, SF_MEM_DEFAULT);
}

void *memalign(size_t alignment, size_t size)
{
    if (!valid_alignment(alignment)) {
        errno = EINVAL;
        return NULL;
    }
    return allocation_result(allocate_aligned(alignment, size), size != 0);
}

void *aligned_alloc(size_t alignment, size_t size)
{
    if (!valid_alignment(alignment) || (size & (alignment - 1))) {
        errno = EINVAL;
        return NULL;
    }
    return allocation_result(allocate_aligned(alignment, size), size != 0);
}

int posix_memalign(void **out, size_t alignment, size_t size)
{
    if (!valid_alignment(alignment) || alignment < sizeof(void *)) {
        return EINVAL;
    }
    /* POSIX reports failures directly and leaves the output pointer intact. */
    int saved = errno;
    void *ptr = allocate_aligned(alignment, size);
    errno = saved;
    if (!ptr && size) {
        return ENOMEM;
    }
    *out = ptr;
    return 0;
}

size_t malloc_usable_size(void *ptr)
{
    return ptr ? sf_malloc_usable_size(ptr) : 0;
}

/* Picolibc's mallinfo references its private sbrk arena. Report only the
 * equivalent SDK counters. The SDK does not count individual free chunks. */
struct mallinfo mallinfo(void)
{
    sf_mem_stats_t stats;
    if (!sf_mem_get_stats(&stats)) {
        return (struct mallinfo){0};
    }
    return (struct mallinfo){
        .arena = stats.capacity,
        .uordblks = stats.used_bytes,
        .fordblks = stats.free_bytes,
    };
}
