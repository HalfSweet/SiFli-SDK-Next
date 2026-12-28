#ifndef SF_MPU_H
#define SF_MPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SF_MPU_SRAM,       /* Outer shareable, uncached, read/write, executable. */
    SF_MPU_WRITE_BACK, /* Private write-back data, read/write, execute never. */
    SF_MPU_UNCACHED,   /* Outer shareable, uncached, read/write, execute never. */
    SF_MPU_NOR,        /* Write-through, read-only, executable. */
} sf_mpu_attr_t;

typedef struct {
    uintptr_t base;
    size_t size;
    sf_mpu_attr_t attr;
} sf_mpu_region_t;

/* The image supplies one policy for the entire core. */
extern const sf_mpu_region_t sf_mpu_regions[];
extern const size_t sf_mpu_region_count;
extern const bool sf_mpu_dcache;

/* Check a complete Armv8-M map without touching hardware. */
bool sf_mpu_validate(const sf_mpu_region_t *regions, size_t count, unsigned slots);

/* Called during single-threaded boot with the MPU and D-cache disabled.
 * A successful initialization is idempotent until reset. */
bool sf_mpu_init(void);
bool sf_mpu_ready(void);

#ifdef __cplusplus
}
#endif
#endif
