#ifndef SF_FLASH_PARTITIONS_H
#define SF_FLASH_PARTITIONS_H

#include "components/flash/flash.h"

/* Private to the generated product table and SDK storage components. */
typedef enum {
    SF_FLASH_SYSTEM, /* Boot files, calibration and other read-only ranges. */
    SF_FLASH_DATA,
    SF_FLASH_APP_A,
    SF_FLASH_APP_B,
    SF_FLASH_OTA_DATA,
} sf_flash_role_t;

struct sf_flash_partition {
    const char *name;
    uint32_t offset, size;
    sf_flash_role_t role;
};

/* Emitted by flash_partitions() in bindings.bzl from the resolved ptab. */
extern const uint32_t sf_flash_base; /* CPU address of NOR offset zero. */
extern const struct sf_flash_partition sf_flash_partitions[];
extern const size_t sf_flash_partition_count;

/* NULL when the product has no partition with this role. Also opens the driver. */
sf_flash_handle_t sf_flash_find(sf_flash_role_t role);
/* True for the application slot that the CPU currently executes. */
bool sf_flash_is_running(sf_flash_handle_t partition);

#endif
