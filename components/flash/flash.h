#ifndef SF_FLASH_H
#define SF_FLASH_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SF_FLASH_SECTOR_SIZE = 4096 };

/* A partition of the product's ptab. Handles are permanent and need no close. */
typedef const struct sf_flash_partition *sf_flash_handle_t;

typedef struct {
    uint32_t offset; /* From the start of the NOR. */
    uint32_t size;
    bool writable; /* Data partitions and the application slot that is not running. */
} sf_flash_info_t;

/* Task context only. One task opens the first partition before others share the
 * driver. Offsets are relative to the partition and every range is checked
 * against it before the NOR is touched. The driver cannot see other bus masters.
 * Stop each DMA or display transfer that reads from NOR before a write or erase.
 * Each command also suspends the address alias. While the application runs
 * through the alias, stop these transfers before a read as well. */
sf_err_t sf_flash_open(const char *name, sf_flash_handle_t *out);
sf_err_t sf_flash_info(sf_flash_handle_t partition, sf_flash_info_t *out);

/* Buffers can have any alignment. The data for a write can reside in NOR. */
sf_err_t sf_flash_read(sf_flash_handle_t partition, uint32_t offset, void *data, size_t size);
/* Programming only clears bits. Erase first unless the target bytes are 0xff.
 * Each step is read back, so SF_ERR_IO also covers a write-protected NOR. */
sf_err_t sf_flash_write(sf_flash_handle_t partition, uint32_t offset, const void *data,
                        size_t size);
/* offset and size are multiples of SF_FLASH_SECTOR_SIZE. Maskable interrupts
 * wait while a sector erases, and are served between sectors. */
sf_err_t sf_flash_erase(sf_flash_handle_t partition, uint32_t offset, size_t size);

#ifdef __cplusplus
}
#endif
#endif
