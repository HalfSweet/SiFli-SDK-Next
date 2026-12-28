#include "components/memory/regions.h"

uintptr_t sf_mem_master_address(uint32_t master, const void *ptr, size_t size, bool write)
{
    if (!ptr || !size || size - 1 > UINTPTR_MAX - (uintptr_t)ptr || !(master & SF_MEM_MASTER_ALL) ||
        (master & (master - 1))) {
        return 0;
    }
    uintptr_t address = (uintptr_t)ptr;
    for (const sf_mem_dma_span_t *span = sf_mem_dma_spans; span->size; ++span) {
        /* Compare offsets so a wrapped end address cannot pass validation. */
        uint32_t allowed = span->masters ? span->masters : SF_MEM_MASTER_GPDMA1;
        if ((allowed & master) && (!write || span->writable) && address >= span->base &&
            size <= span->size && address - span->base <= span->size - size) {
            return !span->ready || span->ready() ? address + span->bus_offset : 0;
        }
    }
    return 0;
}

bool sf_mem_master_accessible(uint32_t master, const void *ptr, size_t size, bool write)
{
    return sf_mem_master_address(master, ptr, size, write) != 0;
}

bool sf_mem_dma_accessible(const void *ptr, size_t size, bool write)
{
    return sf_mem_master_accessible(SF_MEM_MASTER_GPDMA1, ptr, size, write);
}
