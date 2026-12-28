#include "components/efuse/efuse.h"
#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/power/lock.h"
#include "ll_efuse.h"
#include "ll_pmuc.h"
#include <stdatomic.h>

static atomic_flag claimed = ATOMIC_FLAG_INIT;

static sf_err_t read_uid(sf_chip_uid_t *out)
{
    /* Bank 0, bits 0..127. Never inherit MODE from a previous operation. */
    ll_efuse_clear_done(hwp_efusec);
    WRITE_REG(hwp_efusec->CR, (LL_EFUSE_BANK_0 << EFUSEC_CR_BANKSEL_Pos) |
                                  (LL_EFUSE_MODE_READ << EFUSEC_CR_MODE_Pos));
    ll_efuse_start(hwp_efusec);
    for (unsigned n = 0; n < 32768; ++n) {
        if (ll_efuse_is_done(hwp_efusec)) {
            ll_efuse_clear_done(hwp_efusec);
            for (unsigned i = 0; i < sizeof(out->bytes) / 4; ++i) {
                uint32_t word = ll_efuse_read_word(hwp_efusec, LL_EFUSE_BANK_0, i);
                for (unsigned j = 0; j < 4; ++j) {
                    out->bytes[4 * i + j] = word >> (8 * j);
                }
            }
            return SF_OK;
        }
    }
    return SF_ERR_TIMEOUT;
}

sf_err_t sf_efuse_read_uid(sf_chip_uid_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    if (__get_IPSR()) {
        return SF_ERR_INVALID_STATE;
    }
    if (atomic_flag_test_and_set_explicit(&claimed, memory_order_acquire)) {
        return SF_ERR_BUSY;
    }
    /* The read changes the supply, and its timing derives from PCLK1. */
    static sf_clock_client_t clock = {.prepare = sf_clock_refuse};
    sf_err_t err = sf_clock_attach(&clock);
    if (err != SF_OK) {
        atomic_flag_clear_explicit(&claimed, memory_order_release);
        return err;
    }
    sf_power_acquire();
    sf_clock_enable(SF_GATE_EFUSEC);
#ifdef SF32LB52X
    /* SF32LB52 needs >500 ns read timing and a 20 us supply settling
     * interval. Preserve unrelated timing fields and the previous trim. */
    const uint32_t pclk = sf_clock_get_hz(SF_CLOCK_PCLK1);
    uint32_t timing = READ_REG(hwp_efusec->TIMR);
    MODIFY_REG(hwp_efusec->TIMR, EFUSEC_TIMR_THRCK, pclk / 2000000u + 1u);
    uint32_t vout = ll_pmuc_get_hpsys_vout(hwp_pmuc);
    ll_pmuc_set_hpsys_vout(hwp_pmuc, vout < 12 ? 14 : 15);
    __DSB();
    for (uint32_t n = sf_clock_get_hz(SF_CLOCK_HCLK) / 50000u + 1; n; --n) {
        __NOP();
    }
#endif
    err = read_uid(out);
#ifdef SF32LB52X
    ll_pmuc_set_hpsys_vout(hwp_pmuc, vout);
    WRITE_REG(hwp_efusec->TIMR, timing);
#endif
    sf_power_release();
    sf_clock_detach(&clock);
    atomic_flag_clear_explicit(&claimed, memory_order_release);
    return err;
}
