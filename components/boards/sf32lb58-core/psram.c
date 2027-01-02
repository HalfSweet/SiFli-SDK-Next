#include "components/app_entry/psram.h"
#include "components/clock/clock.h"
#include "components/cmsis/cm33.h"
#include "components/psram/sf58.h"
#include "ll_rtc.h"

/* Dual 16 MiB x16 HPI PSRAM dies sit inside the SF32LB586VDD36 SiP on
 * MPI1 (SA00..SA19) and MPI2 (SB00..SB19). On SF32LB58-DevKit-Core the
 * external 1.8 V SiP rail is gated by PBR00 (BGA A15). */
bool sf_app_prepare_psram(void)
{
    ll_rtc_pbr0_force1_enable(hwp_rtc);
    /* Wait at least 1 ms for the external 1.8 V supply to settle before driving SA/SB. */
    for (uint32_t n = (sf_clock_get_hz(SF_CLOCK_HCLK) / 3000000u + 1u) * 1000u; n; --n) {
        __NOP();
    }
    return sf58_psram_prepare();
}
