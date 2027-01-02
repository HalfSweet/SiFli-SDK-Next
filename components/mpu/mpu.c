#include "mpu.h"
#include "components/cmsis/cm33.h"

enum { MAIR_NC, MAIR_WB, MAIR_WT };

static bool ready;

bool sf_mpu_ready(void)
{
    return ready;
}

bool sf_mpu_init(void)
{
    if (ready) {
        return true;
    }
    unsigned slots = _FLD2VAL(MPU_TYPE_DREGION, MPU->TYPE);
    if ((MPU->CTRL & MPU_CTRL_ENABLE_Msk) || (SCB->CCR & SCB_CCR_DC_Msk) ||
        !sf_mpu_validate(sf_mpu_regions, sf_mpu_region_count, slots)) {
        return false;
    }

    bool nor = false;
    for (size_t i = 0; i < sf_mpu_region_count; ++i) {
        if (!sf_mpu_dcache && sf_mpu_regions[i].attr == SF_MPU_WRITE_BACK) {
            return false;
        }
        nor |= sf_mpu_regions[i].attr == SF_MPU_NOR;
    }
    /* Startup enables the I-cache for code executing from NOR. */
    if (nor && (SCB->CCR & SCB_CCR_IC_Msk)) {
        SCB_DisableICache();
    }
    for (unsigned i = 0; i < slots; ++i) {
        ARM_MPU_ClrRegion(i);
    }
    const uint8_t nc = ARM_MPU_ATTR_NON_CACHEABLE;
    const uint8_t wb = ARM_MPU_ATTR_MEMORY_(0, 1, 1, 1);
    const uint8_t wt = ARM_MPU_ATTR_MEMORY_(0, 0, 1, 0);
    ARM_MPU_SetMemAttr(MAIR_NC, ARM_MPU_ATTR(nc, nc));
    ARM_MPU_SetMemAttr(MAIR_WB, ARM_MPU_ATTR(wb, wb));
    ARM_MPU_SetMemAttr(MAIR_WT, ARM_MPU_ATTR(wt, wt));
    for (size_t i = 0; i < sf_mpu_region_count; ++i) {
        const sf_mpu_region_t *r = &sf_mpu_regions[i];
        const bool flash = r->attr == SF_MPU_NOR;
        const bool cached = r->attr == SF_MPU_WRITE_BACK;
        const unsigned index = flash ? MAIR_WT : cached ? MAIR_WB : MAIR_NC;
#ifdef SF_MPU_SRAM_NON_SHAREABLE
        /* On Cortex-M33 fabrics without a global bus exclusive monitor (SF32LB58x),
         * keep internal SRAM Non-shareable so LDREX/STREX atomics use the local
         * monitor while MAIR_NC preserves DMA coherency. */
        const bool non_shareable = flash || cached || r->attr == SF_MPU_SRAM;
#else
        const bool non_shareable = flash || cached;
#endif
        const unsigned share = non_shareable ? ARM_MPU_SH_NON : ARM_MPU_SH_OUTER;
        const bool xn = cached || r->attr == SF_MPU_UNCACHED;
        ARM_MPU_SetRegion(i, ARM_MPU_RBAR(r->base, share, flash, ARM_MPU_AP_NP, xn),
                          ARM_MPU_RLAR(r->base + (r->size - 1), index));
    }
    ARM_MPU_Enable(MPU_CTRL_PRIVDEFENA_Msk);
    if (nor) {
        SCB_EnableICache();
    }
    if (sf_mpu_dcache) {
        SCB_EnableDCache();
    }
    ready = (MPU->CTRL & MPU_CTRL_ENABLE_Msk) && (!nor || (SCB->CCR & SCB_CCR_IC_Msk)) &&
            (((SCB->CCR & SCB_CCR_DC_Msk) != 0) == sf_mpu_dcache);
    return ready;
}
