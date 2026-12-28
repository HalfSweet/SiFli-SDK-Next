#ifndef SF_FTAB_H
#define SF_FTAB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SF_FTAB_BOOTLOADER,
    SF_FTAB_HCPU,
} sf_ftab_image_t;

typedef struct {
    uint32_t base;      /* Image storage address. */
    uint32_t capacity;  /* Partition size in bytes. */
    uint32_t exec_base; /* SRAM load address or XIP address. */
    uint32_t length;    /* ROM header length, not the file size. */
} sf_ftab_info_t;

/* Read an unsigned factory image descriptor. data may be a copy of the table.
 * table_address is its original NOR address. No address stored in the table is
 * dereferenced. On failure, info is unchanged. The caller checks boot policy
 * and validates the actual image against its expected address and vectors. */
bool sf_ftab_read_image(const void *data, size_t size, uint32_t table_address,
                        sf_ftab_image_t image, sf_ftab_info_t *info);

#ifdef __cplusplus
}
#endif

#endif
