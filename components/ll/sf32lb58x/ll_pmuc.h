/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_PMUC_H
#define __LL_PMUC_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_pmuc.h
 * @brief Header-only low-level PMUC APIs for SF32LB58x.
 */

#define LL_PMUC_LPCLK_LRC10 0x00000000U
#define LL_PMUC_LPCLK_LXT32 PMUC_CR_SEL_LPCLK

#define LL_PMUC_WKUP_RTC  PMUC_WER_RTC
#define LL_PMUC_WKUP_WDT1 PMUC_WER_WDT1
#define LL_PMUC_WKUP_WDT2 PMUC_WER_WDT2
#define LL_PMUC_WKUP_PIN0 PMUC_WER_PIN0
#define LL_PMUC_WKUP_PIN1 PMUC_WER_PIN1

#define LL_PMUC_WER_MASK                                                                           \
    (PMUC_WER_RTC | PMUC_WER_WDT1 | PMUC_WER_WDT2 | PMUC_WER_PIN0 | PMUC_WER_PIN1)

static inline void ll_pmuc_request_reboot(PMUC_TypeDef *PMUCx)
{
    SET_BIT(PMUCx->CR, PMUC_CR_REBOOT);
}

static inline void ll_pmuc_clear_reboot_flag(PMUC_TypeDef *PMUCx)
{
    CLEAR_BIT(PMUCx->CR, PMUC_CR_REBOOT);
}

static inline uint32_t ll_pmuc_is_reboot_flag_set(PMUC_TypeDef *PMUCx)
{
    return READ_BIT(PMUCx->CR, PMUC_CR_REBOOT);
}

static inline void ll_pmuc_enter_hibernate(PMUC_TypeDef *PMUCx)
{
    SET_BIT(PMUCx->CR, PMUC_CR_HIBER_EN);
}

static inline void ll_pmuc_select_lpclk(PMUC_TypeDef *PMUCx, uint32_t sel)
{
    MODIFY_REG(PMUCx->CR, PMUC_CR_SEL_LPCLK, sel & PMUC_CR_SEL_LPCLK);
}

static inline void ll_pmuc_enable_wakeup_source(PMUC_TypeDef *PMUCx, uint32_t src_mask)
{
    SET_BIT(PMUCx->WER, src_mask & LL_PMUC_WER_MASK);
}

static inline void ll_pmuc_disable_wakeup_source(PMUC_TypeDef *PMUCx, uint32_t src_mask)
{
    CLEAR_BIT(PMUCx->WER, src_mask & LL_PMUC_WER_MASK);
}

static inline uint32_t ll_pmuc_get_wakeup_status(PMUC_TypeDef *PMUCx)
{
    return READ_REG(PMUCx->WSR);
}

static inline void ll_pmuc_clear_flag_wcr_aon_irq(PMUC_TypeDef *PMUCx)
{
    WRITE_REG(PMUCx->WCR, PMUC_WCR_AON);
}

static inline void ll_pmuc_hxt48_enable_dll_buf(PMUC_TypeDef *PMUCx)
{
    SET_BIT(PMUCx->HXT_CR1, PMUC_HXT_CR1_BUF_DLL_EN);
}

static inline void ll_pmuc_hxt48_disable_dll_buf(PMUC_TypeDef *PMUCx)
{
    CLEAR_BIT(PMUCx->HXT_CR1, PMUC_HXT_CR1_BUF_DLL_EN);
}

static inline void ll_pmuc_hxt48_set_dly(PMUC_TypeDef *PMUCx, uint32_t dly)
{
    MODIFY_REG(PMUCx->HXT_CR3, PMUC_HXT_CR3_DLY,
               MAKE_REG_VAL(dly, PMUC_HXT_CR3_DLY_Msk, PMUC_HXT_CR3_DLY_Pos));
}

static inline uint32_t ll_pmuc_get_hpsys_ldo_vref(PMUC_TypeDef *PMUCx)
{
    return GET_REG_VAL2(PMUCx->LDO_CR, PMUC_LDO_CR_HPSYS_LDO_VREF);
}

static inline void ll_pmuc_set_hpsys_ldo_vref(PMUC_TypeDef *PMUCx, uint32_t vref)
{
    MODIFY_REG(PMUCx->LDO_CR, PMUC_LDO_CR_HPSYS_LDO_VREF,
               MAKE_REG_VAL(vref, PMUC_LDO_CR_HPSYS_LDO_VREF_Msk, PMUC_LDO_CR_HPSYS_LDO_VREF_Pos));
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_PMUC_H */
