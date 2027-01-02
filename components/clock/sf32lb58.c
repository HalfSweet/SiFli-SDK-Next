/* SF32LB58x HCPU clock operating points, HXT48 startup, and bandgap control.
 * See bsp_init.c and HAL_RCC_HCPU_ConfigHCLK in SiFli-SDK. */
#include "components/clock/chip.h"
#include "ll_hpsys_aon.h"
#include "ll_hpsys_cfg.h"

enum { MHZ = 1000000 };

/* SF32LB58x uses a fixed HPSYS LDO rail across active rates. At 240 MHz,
 * PDIV1=2 gives PCLK1=60 MHz and PDIV2=5 gives PCLK2=7.5 MHz. */
const sf_clock_point_t sf_clock_points[] = {
    /* HCLK     source          HDIV PDIV1 PDIV2 supply */
    {12 * MHZ, SF_CLOCK_HXT48, 4, 0, 4, SF_CLOCK_S0},
    {24 * MHZ, SF_CLOCK_HXT48, 2, 0, 4, SF_CLOCK_S0},
    {48 * MHZ, SF_CLOCK_HXT48, 1, 0, 4, SF_CLOCK_S0},
    {72 * MHZ, SF_CLOCK_DLL1, 1, 1, 5, SF_CLOCK_S0},
    {96 * MHZ, SF_CLOCK_DLL1, 1, 1, 5, SF_CLOCK_S0},
    {120 * MHZ, SF_CLOCK_DLL1, 1, 1, 5, SF_CLOCK_S0},
    {144 * MHZ, SF_CLOCK_DLL1, 1, 2, 5, SF_CLOCK_S0},
    {168 * MHZ, SF_CLOCK_DLL1, 1, 2, 5, SF_CLOCK_S0},
    {192 * MHZ, SF_CLOCK_DLL1, 1, 2, 5, SF_CLOCK_S0},
    {216 * MHZ, SF_CLOCK_DLL1, 1, 2, 5, SF_CLOCK_S0},
    {240 * MHZ, SF_CLOCK_DLL1, 1, 2, 5, SF_CLOCK_S0},
};
const size_t sf_clock_point_count = sizeof(sf_clock_points) / sizeof(sf_clock_points[0]);

sf_err_t sf_clock_chip_check(void)
{
    return SF_OK;
}

sf_err_t sf_clock_chip_ensure_hxt48(void)
{
    HPSYS_AON_TypeDef *aon = hwp_hpsys_aon;
    /* Direct SRAM launches start from ROM reset defaults (HRC48 with HXT48 off).
     * Start the crystal here without touching SYS/PERI muxes; sf_clock_hw_switch()
     * moves the muxes atomically inside the masked critical section. */
    if (!ll_aon_hxt48_is_ready(aon)) {
        ll_aon_hxt48_req_set(aon, LL_AON_PM_ACTIVE);
        for (unsigned n = SF_CLOCK_POLLS; !ll_aon_hxt48_is_ready(aon); --n) {
            if (!n) {
                return SF_ERR_TIMEOUT;
            }
        }
    }
    return SF_OK;
}

bool sf_clock_chip_dll2_ready(void)
{
    return true;
}

sf_err_t sf_clock_chip_supply_ready(void)
{
    return SF_OK;
}

sf_err_t sf_clock_hw_supply(sf_clock_supply_t supply)
{
    (void)supply;
    return SF_OK;
}

void sf_clock_chip_power_dll(void)
{
    ll_cfg_hpbg_enable(hwp_hpsys_cfg);
}
