#ifndef SF_MEMORY_REGIONS_H
#define SF_MEMORY_REGIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    /* The image has one primary DMA engine, DMAC1 on SF52 or GPDMA1 on SF57. */
    SF_MEM_MASTER_DMAC1 = 1u << 0,
    SF_MEM_MASTER_GPDMA1 = SF_MEM_MASTER_DMAC1,
    SF_MEM_MASTER_LCDC = 1u << 1,
    SF_MEM_MASTER_EPIC = 1u << 2,
    SF_MEM_MASTER_EXTDMA = 1u << 3,
    SF_MEM_MASTER_EZIP = 1u << 4,
    SF_MEM_MASTER_ALL = SF_MEM_MASTER_GPDMA1 | SF_MEM_MASTER_LCDC | SF_MEM_MASTER_EPIC |
        SF_MEM_MASTER_EXTDMA | SF_MEM_MASTER_EZIP,
};

/* The image plan supplies the DMA grants, terminated by a zero-sized span. */
typedef struct {
    uintptr_t base;
    size_t size;
    bool writable;
    bool (*ready)(void); /* Optional boot-time availability check. */
    uint32_t masters;    /* Zero grants the primary DMA engine only. */
    /* Bus address minus CPU address, modulo the address width. Masters read
     * XIP flash through the S-bus alias, never through the CPU's C-bus view. */
    uintptr_t bus_offset;
} sf_mem_dma_span_t;

extern const sf_mem_dma_span_t sf_mem_dma_spans[];

/* Return the address the bus master drives for a CPU pointer, or zero when the
 * range isn't granted. The full nonempty range must fit one grant. A write
 * targets memory (peripheral RX or a copy destination). Program this value into
 * the controller and pass CPU pointers everywhere else. */
uintptr_t sf_mem_master_address(uint32_t master, const void *ptr, size_t size, bool write);

/* The same check without the address. No heap initialization is needed. */
bool sf_mem_master_accessible(uint32_t master, const void *ptr, size_t size, bool write);

/* Default bus master for the DMA driver. */
bool sf_mem_dma_accessible(const void *ptr, size_t size, bool write);

#ifdef __cplusplus
}
#endif
#endif
