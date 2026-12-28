/* The steps shared by SF32LB52x and SF32LB57x. See HAL_RCC_HCPU_ConfigHCLK and
 * bf0_sys_cfg_sf32lb5?x.c in SiFli-SDK. */
#include "components/clock/chip.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "ll_efuse.h"
#include "ll_hpsys_aon.h"
#include "ll_hpsys_cfg.h"
#include "ll_pmuc.h"
#ifdef SF_CLOCK_XIP
#include "components/clock/nor.h"
#endif

/* The LDO code comes from the eFuse of each chip, 0 before the first change. */
static struct {
    const uint8_t buck;
    uint8_t ldo;
} supplies[] = {[SF_CLOCK_S0] = {.buck = 0xd}, [SF_CLOCK_S1] = {.buck = 0xf}};

uint32_t sf_clock_hw_mask(void)
{
    const uint32_t masked = __get_PRIMASK();
    __disable_irq();
    return masked;
}

void sf_clock_hw_unmask(uint32_t masked)
{
    __set_PRIMASK(masked);
    __ISB();
}

void sf_clock_hw_rates(sf_clock_rates_t *out)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    *out = (sf_clock_rates_t){ll_rcc_get_sys_clock_freq(rcc), ll_rcc_get_hclk_freq(rcc),
                              ll_rcc_get_pclk_freq(rcc), ll_rcc_get_pclk2_freq(rcc)};
}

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

sf_err_t sf_clock_hw_check(void)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    sf_err_t err = sf_clock_chip_check();
    if (err != SF_OK) {
        return err;
    }
#ifdef SF_CLOCK_XIP
    /* An older BL2 leaves the NOR on SYSCLK. */
    if (!sf_clock_nor_ready()) {
        return SF_ERR_INVALID_STATE;
    }
#endif
    if (ll_rcc_get_sys_clock_source(rcc) == LL_RCC_SYS_CLKSRC_HRC48 ||
        ll_rcc_get_peri_clock_source(rcc) != LL_RCC_PERI_CLKSRC_HXT48 ||
        !ll_aon_hxt48_is_ready(hwp_hpsys_aon) ||
        (hwp_hpsys_cfg->SYSCR & HPSYS_CFG_SYSCR_LDO_VSEL)) {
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

sf_err_t sf_clock_hw_start(const sf_clock_point_t *point)
{
    return sf_clock_start_dll(LL_RCC_DLL_INDEX_1, point->hclk_hz * point->hdiv) ? SF_OK
                                                                                : SF_ERR_TIMEOUT;
}

/* At 0 the tick is already pending, and a whole period is left. */
static uint32_t tick_left(void)
{
    const uint32_t left = SysTick->VAL;
    return left ? left : SysTick->LOAD + 1;
}

/* before is tick_left() at the switch. SysTick counted at the new rate since then. */
static void retune_tick(uint32_t before, uint32_t old_hz, uint32_t new_hz)
{
    const uint32_t ctrl = SysTick->CTRL;
    if (!(ctrl & SysTick_CTRL_ENABLE_Msk) || old_hz == new_hz) {
        return;
    }
    /* Every rate is a multiple of 12 MHz, at most 20. The 24-bit counts times 20 fit. */
    const uint32_t from = old_hz / 12000000, to = new_hz / 12000000;
    const uint32_t old_period = SysTick->LOAD + 1, period = old_period * to / from;
    /* Stop first. A tick between the read and the stop would count twice. */
    enum { RESTART = 24 }; /* The cycles until it runs again. */
    SysTick->CTRL = ctrl & ~SysTick_CTRL_ENABLE_Msk;
    const uint32_t after = tick_left();
    int32_t rest = (int32_t)(before * to / from) - (int32_t)(before - after) - RESTART;
    if (after > before) {
        /* It wrapped, and the tick is pending. */
        rest += (int32_t)(period - old_period);
    }
    if (rest <= 0) {
        SCB->ICSR = SCB_ICSR_PENDSTSET_Msk;
        rest += (int32_t)period;
    }
    SysTick->LOAD = (uint32_t)rest;
    SysTick->VAL = 0;
    SysTick->CTRL = ctrl;
    while (!SysTick->VAL) { /* The short period loads on the next clock. */
    }
    SysTick->LOAD = period - 1;
}

void sf_clock_hw_switch(const sf_clock_point_t *point, uint32_t old_hz)
{
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    uint32_t tick;
    if (point->source == SF_CLOCK_DLL1) {
        ll_rcc_set_apb1_div(rcc, point->pdiv1);
        ll_rcc_set_apb2_div(rcc, point->pdiv2);
        tick = tick_left();
        ll_rcc_set_ahb_div(rcc, point->hdiv);
        __DSB();
        ll_rcc_set_sys_clock_source(rcc, LL_RCC_SYS_CLKSRC_DLL1);
    } else {
        /* Leave a fast source before the bus dividers shrink. */
        tick = tick_left();
        ll_rcc_set_sys_clock_source(rcc, LL_RCC_SYS_CLKSRC_HXT48);
        __DSB();
        ll_rcc_set_ahb_div(rcc, point->hdiv);
        ll_rcc_set_apb1_div(rcc, point->pdiv1);
        ll_rcc_set_apb2_div(rcc, point->pdiv2);
    }
    __DSB();
    __ISB();
    retune_tick(tick, old_hz, point->hclk_hz);
    if (point->source != SF_CLOCK_DLL1) {
        ll_rcc_dll_disable(rcc, LL_RCC_DLL_INDEX_1);
    }
}

uint32_t sf_clock_hw_dll2_hz(void)
{
    const uint32_t cr = hwp_hpsys_rcc->DLL2CR;
    if (!(cr & HPSYS_RCC_DLL2CR_EN)) {
        return 0;
    }
    const uint32_t hz = (_FLD2VAL(HPSYS_RCC_DLL2CR_STG, cr) + 1) * 24000000u;
    return cr & HPSYS_RCC_DLL2CR_OUT_DIV2_EN ? hz / 2 : hz;
}

sf_err_t sf_clock_hw_dll2_start(uint32_t hz)
{
    /* 288 MHz is the limit on S0. */
    if (hz % 24000000 || hz < 48000000 || hz > 288000000) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!ll_aon_hxt48_is_ready(hwp_hpsys_aon) ||
        (hwp_hpsys_cfg->SYSCR & HPSYS_CFG_SYSCR_LDO_VSEL)) {
        return SF_ERR_INVALID_STATE;
    }
    return sf_clock_start_dll(LL_RCC_DLL_INDEX_2, hz) ? SF_OK : SF_ERR_TIMEOUT;
}

void sf_clock_hw_dll2_stop(void)
{
    ll_rcc_dll_disable(hwp_hpsys_rcc, LL_RCC_DLL_INDEX_2);
}
