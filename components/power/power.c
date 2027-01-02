#include "components/power/power.h"
#include "components/cmsis/cm33.h"
#include "components/lptim/lptim.h"
#include "components/power/lock.h"
#include "components/runtime/tick.h"
#include "ll_hpsys_aon.h"
#include "ll_lptim.h"
#include "ll_mpi.h"
#include "ll_pmuc.h"
#include "ll_rcc.h"
#include <stdbool.h>

enum { POLLS = 1000000, IRQ_WORDS = 8 };

/* Upstream bf0_pm.c sifli_light_handler. DLL2 feeds the NOR that an XIP image
 * executes from, so run in SRAM and touch nothing but registers: no calls, no
 * constants outside this section, no data in PSRAM. PRIMASK is set. It does not
 * mask the NMI, which only HPSYS_CFG DBGR.LP2HP_NMIE can raise here. No SDK
 * component sets that bit. */
__attribute__((noinline, section(".ramfunc"))) static bool stop_clocks(void)
{
    HPSYS_RCC_TypeDef *const rcc = hwp_hpsys_rcc;
    HPSYS_AON_TypeDef *const aon = hwp_hpsys_aon;
    const uint32_t gates = rcc->ENR2;
    const uint32_t csr = rcc->CSR;
    const uint32_t dll1 = rcc->DLL1CR;
    const uint32_t dll2 = rcc->DLL2CR;
#if defined(SF32LB58X)
    const uint32_t dll3 = rcc->DLL3CR;
#endif
    const uint32_t acr = aon->ACR;
    const uint32_t hrc48 = acr & HPSYS_AON_ACR_HRC48_REQ;
    uint32_t n = POLLS;

    while (((gates & HPSYS_RCC_ENR2_MPI1) && (hwp_mpi1->SR & MPI_SR_BUSY)) ||
#if defined(SF32LB57X) || defined(SF32LB58X)
           ((gates & HPSYS_RCC_ENR2_MPI3) && (hwp_mpi3->SR & MPI_SR_BUSY)) ||
#endif
#if defined(SF32LB58X)
           ((gates & HPSYS_RCC_ENR2_MPI4) && (hwp_mpi4->SR & MPI_SR_BUSY)) ||
#endif
           ((gates & HPSYS_RCC_ENR2_MPI2) && (hwp_mpi2->SR & MPI_SR_BUSY))) {
        if (!--n) {
            return false;
        }
    }
    aon->ACR |= HPSYS_AON_ACR_HRC48_REQ;
    for (n = POLLS; !(aon->ACR & HPSYS_AON_ACR_HRC48_RDY);) {
        if (!--n) {
            aon->ACR = (aon->ACR & ~HPSYS_AON_ACR_HRC48_REQ) | hrc48;
            return false;
        }
    }
    rcc->CSR =
        (csr & ~HPSYS_RCC_CSR_SEL_SYS_Msk) | (LL_RCC_SYS_CLKSRC_HRC48 << HPSYS_RCC_CSR_SEL_SYS_Pos);
    __DSB();
    rcc->DLL1CR = dll1 & ~HPSYS_RCC_DLL1CR_EN;
    rcc->DLL2CR = dll2 & ~HPSYS_RCC_DLL2CR_EN;
#if defined(SF32LB58X)
    rcc->DLL3CR = dll3 & ~HPSYS_RCC_DLL3CR_EN;
#endif
    aon->ISSR &= ~HPSYS_AON_ISSR_HP_ACTIVE;
    aon->PMR = LL_AON_PM_LIGHT << HPSYS_AON_PMR_MODE_Pos;
    __DSB();
    __WFI();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    __NOP();
    aon->PMR = LL_AON_PM_ACTIVE << HPSYS_AON_PMR_MODE_Pos;

    /* The caller lives in NOR. Without its clock only a reset can recover. */
    for (n = POLLS; (acr & HPSYS_AON_ACR_HXT48_RDY) && !(aon->ACR & HPSYS_AON_ACR_HXT48_RDY);) {
        if (!--n) {
            goto reset;
        }
    }
    rcc->DLL1CR = dll1;
    rcc->DLL2CR = dll2;
#if defined(SF32LB58X)
    rcc->DLL3CR = dll3;
#endif
    for (n = 480; n; --n) { /* 10 us on HRC48, as HAL_RCC_HCPU_EnableDLL. */
        __NOP();
    }
    for (n = POLLS; ((dll1 & HPSYS_RCC_DLL1CR_EN) && !(rcc->DLL1CR & HPSYS_RCC_DLL1CR_READY)) ||
#if defined(SF32LB58X)
                    ((dll3 & HPSYS_RCC_DLL3CR_EN) && !(rcc->DLL3CR & HPSYS_RCC_DLL3CR_READY)) ||
#endif
                    ((dll2 & HPSYS_RCC_DLL2CR_EN) && !(rcc->DLL2CR & HPSYS_RCC_DLL2CR_READY));) {
        if (!--n) {
            goto reset;
        }
    }
    rcc->CSR = csr;
    __DSB();
    aon->ISSR |= HPSYS_AON_ISSR_HP_ACTIVE;
    aon->ACR = (aon->ACR & ~HPSYS_AON_ACR_HRC48_REQ) | hrc48;
    __DSB();
    __ISB();
    return true;

reset:
    SCB->AIRCR = (0x5FAUL << SCB_AIRCR_VECTKEY_Pos) | SCB_AIRCR_SYSRESETREQ_Msk;
    __DSB();
    for (;;) {
        __NOP();
    }
}

/* Two equal samples cross from the LPCLK domain. */
static uint32_t ticks(void)
{
    uint32_t previous, now = ll_lptim_get_counter(hwp_lptim1);
    do {
        previous = now;
        now = ll_lptim_get_counter(hwp_lptim1);
    } while (now != previous);
    return now;
}

static bool interrupt_pending(void)
{
    for (unsigned i = 0; i < IRQ_WORDS; ++i) {
        if (NVIC->ISPR[i] & NVIC->ISER[i]) {
            return true;
        }
    }
    return false;
}

/* Interrupts masked, LPTIM1 running. */
static sf_err_t enter(uint32_t wanted, uint32_t *woke)
{
    HPSYS_AON_TypeDef *aon = hwp_hpsys_aon;
    const uint32_t wer = aon->WER;
    const uint32_t rtc = hwp_pmuc->WER & PMUC_WER_RTC;
    uint32_t enabled[IRQ_WORDS];
    sf_err_t err = SF_ERR_BUSY;

    aon->WER = wanted;
    if (wanted & LL_AON_WKUP_RTC) {
        ll_pmuc_enable_wakeup_source(hwp_pmuc, LL_PMUC_WKUP_RTC);
    }
    /* Drop events that software has already served, then look for new ones. */
    ll_aon_clear_wakeup_flag(aon, aon->WSR | LL_AON_WKUP_AON);
    __DSB();
    if (!sf_power_holds() && !interrupt_pending() && !(aon->WSR & wanted) &&
        !ll_lptim_get_auto_reload_flag(hwp_lptim1)) {
        /* HXT48 needs 2 ms to settle. The reset default of 1 ms is too short.
         * See HAL_PMU_Init. The setting affects only later oscillator starts. */
        ll_pmuc_hxt48_set_dly(hwp_pmuc, PMUC_HXT_CR3_DLY_Msk >> PMUC_HXT_CR3_DLY_Pos);
#if defined(SF32LB57X) || defined(SF32LB58X)
        ll_rcc_dbg_sysclk_swlp_enable(hwp_hpsys_rcc); /* As HAL_RCC_Init. */
#endif
        const uint32_t systick = SysTick->CTRL;
        SysTick->CTRL = systick & ~(SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk);
        const uint32_t tick = SCB->ICSR & SCB_ICSR_PENDSTSET_Msk;
        SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
        /* A pending interrupt ends WFI even under PRIMASK. Leave only AON. */
        for (unsigned i = 0; i < IRQ_WORDS; ++i) {
            enabled[i] = NVIC->ISER[i];
            NVIC->ICER[i] = UINT32_MAX;
        }
        NVIC_ClearPendingIRQ(AON_IRQn);
        NVIC_EnableIRQ(AON_IRQn);
        __DSB();
        __ISB();
        err = stop_clocks() ? SF_OK : SF_ERR_TIMEOUT;
        *woke = aon->WSR & wanted;
        ll_aon_clear_wakeup_flag(aon, aon->WSR | LL_AON_WKUP_AON);
        __DSB();
        NVIC_DisableIRQ(AON_IRQn);
        NVIC_ClearPendingIRQ(AON_IRQn);
        for (unsigned i = 0; i < IRQ_WORDS; ++i) {
            NVIC->ISER[i] = enabled[i];
        }
        SCB->ICSR = tick;
        SysTick->CTRL = systick;
    }
    if ((wanted & LL_AON_WKUP_RTC) && !rtc) {
        ll_pmuc_disable_wakeup_source(hwp_pmuc, LL_PMUC_WKUP_RTC);
    }
    aon->WER = wer;
    return err;
}

sf_err_t sf_power_light_sleep(const sf_power_sleep_config_t *config, sf_power_wake_t *out)
{
    if (!config || !out || config->lpclk_hz < 256 || config->lpclk_hz > 65535 ||
        config->timeout_ms < 20 || config->timeout_ms > 60000 ||
        (config->sources & ~(uint32_t)(SF_POWER_WAKE_RTC | SF_POWER_WAKE_GPIO))) {
        return SF_ERR_INVALID_ARG;
    }
    /* PSRAM stops with DLL2, so the caller cannot have its stack there. */
    if (__get_IPSR() || __get_PRIMASK() || __get_BASEPRI() ||
        (uintptr_t)__builtin_frame_address(0) >> 28 != 2) {
        return SF_ERR_INVALID_STATE;
    }
    const uint32_t period = (uint32_t)((uint64_t)config->timeout_ms * config->lpclk_hz / 1000);
    const sf_lptim_config_t timing = {
        .clock = SF_LPTIM_LPCLK,
        .divider = 1,
        .reload = period - 1,
    };
    /* Before the claim. LPTIM1 cannot be closed while the scheduler is suspended. */
    if (!sf_runtime_tick_suspend()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_lptim_handle_t timer;
    sf_err_t err = sf_lptim_open(&sf_lptim1, &timing, &timer);
    if (err != SF_OK) {
        sf_runtime_tick_resume(0);
        return err;
    }
    uint32_t elapsed = 0;
    err = sf_lptim_start(timer);
    if (err == SF_OK) {
        uint32_t wanted = LL_AON_WKUP_LPTIM1;
        wanted |= config->sources & SF_POWER_WAKE_RTC ? LL_AON_WKUP_RTC : 0;
        wanted |= config->sources & SF_POWER_WAKE_GPIO ? LL_AON_WKUP_GPIO1 : 0;
        uint32_t woke = 0;

        __disable_irq();
        ll_lptim_enable_auto_reload_wakeup(hwp_lptim1);
        const uint32_t start = ticks();
        err = enter(wanted, &woke);
        uint32_t end = ticks();
        if (ll_lptim_get_auto_reload_flag(hwp_lptim1)) {
            end = ticks() + period; /* The counter wrapped once. */
        }
        /* Clear the enable before the flag, as HAL_LPTIM_IRQHandler. */
        ll_lptim_disable_auto_reload_wakeup(hwp_lptim1);
        ll_lptim_clear_wakeup_flags(hwp_lptim1);

        /* A failed attempt also stops SysTick while it polls. SF_ERR_BUSY does not. */
        if (err != SF_ERR_BUSY) {
            elapsed = (uint32_t)((uint64_t)(end - start) * 1000 / config->lpclk_hz);
        }
        if (err == SF_OK) {
            out->sources = (woke & LL_AON_WKUP_LPTIM1 ? SF_POWER_WAKE_TIMER : 0) |
                           (woke & LL_AON_WKUP_RTC ? SF_POWER_WAKE_RTC : 0) |
                           (woke & LL_AON_WKUP_GPIO1 ? SF_POWER_WAKE_GPIO : 0);
            out->elapsed_ms = elapsed;
        }
    }
    sf_runtime_tick_resume(elapsed);
    sf_err_t closed = sf_lptim_close(timer);
    return err == SF_OK ? closed : err;
}
