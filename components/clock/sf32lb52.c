#include "components/clock/chip.h"
#include "components/clock/dvfs_52_57.h"
#include "components/cmsis/cm33.h"
#include "ll_efuse.h"
#include "ll_hpsys_cfg.h"
#include "ll_pmuc.h"

enum { MHZ = 1000000 };

/* HAL_RCC_HCPU_ConfigHCLK in SiFli-SDK has the limits. The D modes below S0 stop
 * DLL2, which feeds the boot NOR, so the slow rates stay on S0 too. */
const sf_clock_point_t sf_clock_points[] = {
    /* HCLK     source          HDIV PDIV1 PDIV2 supply */
    {12 * MHZ, SF_CLOCK_HXT48, 4, 0, 4, SF_CLOCK_S0},
    {24 * MHZ, SF_CLOCK_HXT48, 2, 0, 4, SF_CLOCK_S0},
    {48 * MHZ, SF_CLOCK_HXT48, 1, 0, 4, SF_CLOCK_S0},
    {72 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S0},
    {96 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S0},
    {120 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S0},
    {144 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S0},
    {168 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S1},
    {192 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S1},
    {216 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S1},
    {240 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S1},
};
const size_t sf_clock_point_count = sizeof(sf_clock_points) / sizeof(sf_clock_points[0]);

sf_err_t sf_clock_chip_check(void)
{
    /* The letter series, from revision A4, keeps its trim in other eFuse words. */
    return ll_cfg_get_revision_id(hwp_hpsys_cfg) > 3 ? SF_ERR_NOT_SUPPORTED : SF_OK;
}

void sf_clock_chip_power_dll(void)
{
    /* Without this bandgap a DLL reports READY but has no output clock, and the first
     * access from it hangs the bus. The bits survive a watchdog reset. */
    SET_BIT(hwp_hpsys_cfg->CAU2_CR, HPSYS_CFG_CAU2_CR_HPBG_EN);
    SET_BIT(hwp_hpsys_cfg->CAU2_CR, HPSYS_CFG_CAU2_CR_HPBG_VDDPSW_EN);
}

uint32_t sf_clock_chip_trim_begin(void)
{
    /* As in components/efuse: >500 ns read timing and a raised, settled supply. */
    const uint32_t vout = ll_pmuc_get_hpsys_vout(hwp_pmuc);
    MODIFY_REG(hwp_efusec->TIMR, EFUSEC_TIMR_THRCK,
               ll_rcc_get_pclk_freq(hwp_hpsys_rcc) / (2 * MHZ) + 1);
    ll_pmuc_set_hpsys_vout(hwp_pmuc, vout < 12 ? 14 : 15);
    __DSB();
    sf_clock_wait_us(20);
    return vout;
}

void sf_clock_chip_trim_end(uint32_t vout)
{
    ll_pmuc_set_hpsys_vout(hwp_pmuc, vout);
}
