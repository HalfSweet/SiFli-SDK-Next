/* The steps shared by SF32LB52x, SF32LB57x and SF32LB58x. See HAL_RCC_HCPU_ConfigHCLK. */
#include "components/clock/chip.h"
#include "components/cmsis/cm33.h"
#include "ll_hpsys_aon.h"
#ifdef SF_CLOCK_XIP
#include "components/clock/nor.h"
#endif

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

sf_err_t sf_clock_hw_check(void)
{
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
    return sf_clock_chip_supply_ready();
}

bool sf_clock_hw_needs_switch(const sf_clock_point_t *next)
{
    (void)next;
    HPSYS_RCC_TypeDef *rcc = hwp_hpsys_rcc;
    return ll_rcc_get_sys_clock_source(rcc) == LL_RCC_SYS_CLKSRC_HRC48 ||
           ll_rcc_get_peri_clock_source(rcc) != LL_RCC_PERI_CLKSRC_HXT48;
}

sf_err_t sf_clock_hw_prepare_source(void)
{
    return sf_clock_chip_ensure_hxt48();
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
    if (ll_rcc_get_peri_clock_source(rcc) != LL_RCC_PERI_CLKSRC_HXT48) {
        ll_rcc_set_peri_clock_source(rcc, LL_RCC_PERI_CLKSRC_HXT48);
    }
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

static uint32_t dll_hz(uint32_t cr)
{
    if (!(cr & HPSYS_RCC_DLL2CR_EN)) {
        return 0u;
    }
    const uint32_t hz = (_FLD2VAL(HPSYS_RCC_DLL2CR_STG, cr) + 1u) * 24000000u;
    return cr & HPSYS_RCC_DLL2CR_OUT_DIV2_EN ? hz / 2u : hz;
}

uint32_t sf_clock_hw_dll2_hz(void)
{
    return dll_hz(hwp_hpsys_rcc->DLL2CR);
}

sf_err_t sf_clock_hw_dll2_start(uint32_t hz)
{
#ifdef SF32LB58X
    /* SF32LB58x supports up to 336 MHz DLL2 (168 MHz DDR x16 HPI PSRAM). */
    const uint32_t max_hz = 336000000u;
#else
    /* 288 MHz is the limit on S0. */
    const uint32_t max_hz = 288000000u;
#endif
    if (hz % 24000000u || hz < 48000000u || hz > max_hz) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!sf_clock_chip_dll2_ready()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = sf_clock_chip_ensure_hxt48();
    if (err != SF_OK) {
        return err;
    }
    return sf_clock_start_dll(LL_RCC_DLL_INDEX_2, hz) ? SF_OK : SF_ERR_TIMEOUT;
}

void sf_clock_hw_dll2_stop(void)
{
    ll_rcc_dll_disable(hwp_hpsys_rcc, LL_RCC_DLL_INDEX_2);
}

uint32_t sf_clock_hw_dll3_hz(void)
{
#ifdef SF32LB58X
    _Static_assert(HPSYS_RCC_DLL3CR_EN == HPSYS_RCC_DLL2CR_EN &&
                       HPSYS_RCC_DLL3CR_STG_Msk == HPSYS_RCC_DLL2CR_STG_Msk &&
                       HPSYS_RCC_DLL3CR_STG_Pos == HPSYS_RCC_DLL2CR_STG_Pos &&
                       HPSYS_RCC_DLL3CR_OUT_DIV2_EN == HPSYS_RCC_DLL2CR_OUT_DIV2_EN,
                   "DLL3CR layout matches DLL2CR");
    return dll_hz(hwp_hpsys_rcc->DLL3CR);
#else
    return 0u;
#endif
}

sf_err_t sf_clock_hw_dll3_start(uint32_t hz)
{
#ifdef SF32LB58X
    if (hz % 24000000u || hz < 48000000u || hz > 288000000u) {
        return SF_ERR_NOT_SUPPORTED;
    }
    sf_err_t err = sf_clock_chip_ensure_hxt48();
    if (err != SF_OK) {
        return err;
    }
    return sf_clock_start_dll(LL_RCC_DLL_INDEX_3, hz) ? SF_OK : SF_ERR_TIMEOUT;
#else
    (void)hz;
    return SF_ERR_NOT_SUPPORTED;
#endif
}

void sf_clock_hw_dll3_stop(void)
{
#ifdef SF32LB58X
    ll_rcc_dll_disable(hwp_hpsys_rcc, LL_RCC_DLL_INDEX_3);
#endif
}
