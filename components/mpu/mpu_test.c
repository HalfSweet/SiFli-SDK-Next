#include "mpu.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(EXIT_FAILURE);                                                                    \
        }                                                                                          \
    } while (0)

int main(void)
{
    /* Two simulated PSRAM banks with adjacent, uncached DMA tails. Order is arbitrary. */
    sf_mpu_region_t regions[] = {
        {0x20000000, 0x280000, SF_MPU_SRAM},       {0x12000000, 0x1000000, SF_MPU_NOR},
        {0x60000000, 0xf00000, SF_MPU_WRITE_BACK}, {0x60f00000, 0x100000, SF_MPU_UNCACHED},
        {0x70700000, 0x100000, SF_MPU_UNCACHED},   {0x70000000, 0x700000, SF_MPU_WRITE_BACK},
    };
    const unsigned count = sizeof(regions) / sizeof(regions[0]);
    CHECK(sf_mpu_validate(regions, count, count));
    CHECK(!sf_mpu_validate(regions, count, count - 1));
    CHECK(!sf_mpu_validate(regions, 0, count));
    CHECK(!sf_mpu_validate(NULL, count, count));
    regions[5].size += 32;
    CHECK(!sf_mpu_validate(regions, count, count));
    regions[5] = (sf_mpu_region_t){0x60000100, 32, SF_MPU_UNCACHED};
    CHECK(!sf_mpu_validate(regions, count, count));
    regions[5] = regions[0];
    CHECK(!sf_mpu_validate(regions, count, count));

    sf_mpu_region_t edge = {0xffffffe0, 32, SF_MPU_SRAM};
    CHECK(sf_mpu_validate(&edge, 1, 1));
    edge.size = 64;
    CHECK(!sf_mpu_validate(&edge, 1, 1));
    edge.size = 0;
    CHECK(!sf_mpu_validate(&edge, 1, 1));
    edge = (sf_mpu_region_t){0, 32, SF_MPU_SRAM};
    CHECK(sf_mpu_validate(&edge, 1, 1));
    edge.base = 1;
    CHECK(!sf_mpu_validate(&edge, 1, 1));
    edge = (sf_mpu_region_t){0, 33, SF_MPU_SRAM};
    CHECK(!sf_mpu_validate(&edge, 1, 1));
    edge = (sf_mpu_region_t){0, 32, (sf_mpu_attr_t)-1};
    CHECK(!sf_mpu_validate(&edge, 1, 1));
#if UINTPTR_MAX > UINT32_MAX
    edge = (sf_mpu_region_t){UINT64_C(1) << 32, 32, SF_MPU_SRAM};
    CHECK(!sf_mpu_validate(&edge, 1, 1));
    edge = (sf_mpu_region_t){0, SIZE_MAX - 31, SF_MPU_SRAM};
    CHECK(!sf_mpu_validate(&edge, 1, 1));
#endif
    return 0;
}
