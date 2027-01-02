/* DVFS rail management shared by SF32LB52x and SF32LB57x. */
#include "components/clock/chip.h"
#include "components/clock/dvfs_52_57.h"
#include "components/clock/gate.h"
#include "ll_efuse.h"
#include "ll_hpsys_aon.h"
#include "ll_hpsys_cfg.h"
#include "ll_pmuc.h"

/* The LDO code comes from the eFuse of each chip, 0 before the first change. */
static struct {
    const uint8_t buck;
    uint8_t ldo;
} supplies[] = {[SF_CLOCK_S0] = {.buck = 0xd}, [SF_CLOCK_S1] = {.buck = 0xf}};

static bool read_trim(void)
{
    sf_clock_enable(SF_GATE_EFUSEC);
    const uint32_t saved = sf_clock_chip_trim_begin();
    /* Start with an explicit read-only command. */
    ll_efuse_clear_done(hwp_efusec);
    WRITE_REG(hwp_efusec->CR, (LL_EFUSE_BANK_1 << EFUSEC_CR_BANKSEL_Pos) |
                                  (LL_EFUSE_MODE_READ << EFUSEC_CR_MODE_Pos));
    ll_efuse_start(hwp_efusec);
    unsigned n = SF_CLOCK_POLLS;
    while (!ll_efuse_is_done(hwp_efusec) && --n) {
    }
    ll_efuse_clear_done(hwp_efusec);
    sf_clock_chip_trim_end(saved);
    const uint32_t trim = ll_efuse_read_word(hwp_efusec, LL_EFUSE_BANK_1, 0);
    const uint32_t s0 = (trim >> 4) & 0xf;
    const uint32_t s1 = (ll_efuse_read_word(hwp_efusec, LL_EFUSE_BANK_1, 3) >> 12) & 0xf;
    if (!n || !s0 || !s1) {
        return false;
    }
    MODIFY_REG(hwp_pmuc->BUCK_CR1, PMUC_BUCK_CR1_BG_BUF_VOS_TRIM | PMUC_BUCK_CR1_BG_BUF_VOS_POLAR,
               ((trim & 7u) << PMUC_BUCK_CR1_BG_BUF_VOS_TRIM_Pos) |
                   (((trim >> 3) & 1u) << PMUC_BUCK_CR1_BG_BUF_VOS_POLAR_Pos));
    supplies[SF_CLOCK_S0].ldo = (uint8_t)s0;
    supplies[SF_CLOCK_S1].ldo = (uint8_t)s1;
    return true;
}

sf_err_t sf_clock_chip_ensure_hxt48(void)
{
    return ll_aon_hxt48_is_ready(hwp_hpsys_aon) ? SF_OK : SF_ERR_INVALID_STATE;
}

bool sf_clock_chip_dll2_ready(void)
{
    return !(hwp_hpsys_cfg->SYSCR & HPSYS_CFG_SYSCR_LDO_VSEL);
}

sf_err_t sf_clock_chip_supply_ready(void)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    if (ll_rcc_get_sys_clock_source(rcc) == LL_RCC_SYS_CLKSRC_HRC48 ||
        ll_rcc_get_peri_clock_source(rcc) != LL_RCC_PERI_CLKSRC_HXT48 ||
        !ll_aon_hxt48_is_ready(hwp_hpsys_aon) || !sf_clock_chip_dll2_ready()) {
        return SF_ERR_INVALID_STATE;
    }
    return supplies[SF_CLOCK_S1].ldo || read_trim() ? SF_OK : SF_ERR_IO;
}

sf_err_t sf_clock_hw_supply(sf_clock_supply_t supply)
{
    const uint32_t buck = supplies[supply].buck, ldo = supplies[supply].ldo;
    const uint32_t old_buck = ll_pmuc_get_buck_vout(hwp_pmuc);
    const uint32_t old_ldo = ll_pmuc_get_hpsys_vout(hwp_pmuc);
    if (old_buck == buck && old_ldo == ldo) {
        return SF_OK;
    }
    MODIFY_REG(hwp_pmuc->BUCK_VOUT, PMUC_BUCK_VOUT_VOUT, buck << PMUC_BUCK_VOUT_VOUT_Pos);
    ll_pmuc_set_hpsys_vout(hwp_pmuc, ldo);
    if (buck > old_buck || ldo > old_ldo) {
        sf_clock_wait_us(250);
    }
    return ll_pmuc_get_buck_vout(hwp_pmuc) == buck && ll_pmuc_get_hpsys_vout(hwp_pmuc) == ldo
               ? SF_OK
               : SF_ERR_IO;
}
