#include "components/clock/chip.h"
#include "components/clock/dvfs_52_57.h"
#include "ll_hpsys_cfg.h"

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
    return SF_OK;
}

void sf_clock_chip_power_dll(void)
{
    ll_cfg_anau_bandgap_enable(hwp_hpsys_cfg);
}

uint32_t sf_clock_chip_trim_begin(void)
{
    return 0;
}

void sf_clock_chip_trim_end(uint32_t saved)
{
    (void)saved;
}
