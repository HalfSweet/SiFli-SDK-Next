#ifndef SF_EXTDMA_H
#define SF_EXTDMA_H

#include "components/driver/error.h"
#include "components/driver/event.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_extdma *sf_extdma_handle_t;

/* SF32LB52 HCPU has one independent memory engine. Claim it before sharing
 * the handle. Use task context and quiesce other callers before close. */
sf_err_t sf_extdma_open(sf_extdma_handle_t *out);
sf_err_t sf_extdma_close(sf_extdma_handle_t engine);

/* All sizes are in bytes. Use non-overlapping word-aligned buffers and
 * 1..0xfffff whole words. A fill repeats the native 32-bit pattern. */
sf_err_t sf_extdma_copy(sf_extdma_handle_t engine, void *dst, const void *src, size_t size);
sf_err_t sf_extdma_fill(sf_extdma_handle_t engine, void *dst, uint32_t pattern, size_t size);

/* Retain the buffers until DONE or ERROR in IRQ context, or until cancel
 * returns. Do not call this driver from the callback. One operation at a time. */
sf_err_t sf_extdma_copy_async(sf_extdma_handle_t engine, void *dst, const void *src, size_t size,
                              sf_dma_callback_t done, void *user);
sf_err_t sf_extdma_fill_async(sf_extdma_handle_t engine, void *dst, uint32_t pattern, size_t size,
                              sf_dma_callback_t done, void *user);
/* Idempotent. Cancellation aborts an outstanding job without a callback. */
sf_err_t sf_extdma_cancel(sf_extdma_handle_t engine);

#ifdef __cplusplus
}
#endif
#endif
