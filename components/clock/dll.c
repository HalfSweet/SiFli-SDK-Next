#include "components/clock/chip.h"
#include "components/cmsis/cm33.h"
#include "ll_hpsys_aon.h"
#include "ll_pmuc.h"

void sf_clock_wait_us(uint32_t us)
{
    /* One pass takes three cycles or more. */
    for (uint32_t n = (ll_rcc_get_hclk_freq(hwp_hpsys_rcc) / 3000000 + 1) * us; n; --n) {
        __NOP();
    }
}

bool sf_clock_start_dll(uint32_t dll, uint32_t hz)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    ll_aon_hxt48_req_set(hwp_hpsys_aon, LL_AON_PM_ACTIVE);
    /* A RAM launch bypasses NOR boot's HXT48 buffer setup. READY alone can assert
     * with the crystal input disconnected. */
    ll_pmuc_hxt48_enable_dll_buf(hwp_pmuc);
    if (!(hwp_pmuc->HXT_CR1 & PMUC_HXT_CR1_BUF_DLL_EN)) {
        return false;
    }
    sf_clock_chip_power_dll();
    ll_rcc_dll_disable(rcc, dll);
    ll_rcc_dll_set_in_div2(rcc, dll, 1);
    ll_rcc_dll_set_out_div2(rcc, dll, 0);
    ll_rcc_dll_set_stg(rcc, dll, hz / 24000000 - 1);
    ll_rcc_dll_enable(rcc, dll);
    sf_clock_wait_us(10);
    for (unsigned n = SF_CLOCK_POLLS; !ll_rcc_dll_is_ready(rcc, dll); --n) {
        if (!n) {
            ll_rcc_dll_disable(rcc, dll);
            return false;
        }
    }
    return true;
}
