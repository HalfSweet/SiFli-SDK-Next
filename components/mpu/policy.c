#include "mpu.h"

bool sf_mpu_validate(const sf_mpu_region_t *regions, size_t count, unsigned slots)
{
    if (!regions || !count || count > slots) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const sf_mpu_region_t *r = &regions[i];
        if (!r->size || (r->base & 31u) || (r->size & 31u) || (unsigned)r->attr > SF_MPU_NOR) {
            return false;
        }
#if UINTPTR_MAX > UINT32_MAX
        if (r->base > UINT32_MAX || r->size > UINT32_MAX) {
            return false;
        }
#endif
        /* The inclusive limit can be UINT32_MAX. Check before adding. */
        if (r->size - 1 > UINT32_MAX - r->base) {
            return false;
        }
        uintptr_t limit = r->base + (r->size - 1);
        for (size_t j = 0; j < i; ++j) {
            const sf_mpu_region_t *other = &regions[j];
            if (other->base <= limit && r->base <= other->base + (other->size - 1)) {
                return false;
            }
        }
    }
    return true;
}
