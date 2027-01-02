/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_HPSYS_AON_H
#define __LL_HPSYS_AON_H

#include <stddef.h>
#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_hpsys_aon.h
 * @brief Header-only low-level HPSYS_AON APIs for SF32LB58x.
 */

#define LL_AON_PM_ACTIVE  (0U)
#define LL_AON_PM_LIGHT   (1U)
#define LL_AON_PM_DEEP    (2U)
#define LL_AON_PM_STANDBY (3U)

#define LL_AON_PIN_MODE_HIGH_LEVEL            0x0U
#define LL_AON_PIN_MODE_LOW_LEVEL             0x1U
#define LL_AON_PIN_MODE_POS_EDGE              0x2U
#define LL_AON_PIN_MODE_NEG_EDGE              0x3U
#define LL_AON_PIN_MODE_BOTH_EDGE_HIGH_ACTIVE 0x4U
#define LL_AON_PIN_MODE_BOTH_EDGE_LOW_ACTIVE  0x5U

#define LL_AON_WKUP_RTC       HPSYS_AON_WER_RTC
#define LL_AON_WKUP_GPIO1     HPSYS_AON_WER_GPIO1
#define LL_AON_WKUP_LPTIM1    HPSYS_AON_WER_LPTIM1
#define LL_AON_WKUP_LPCOMP    HPSYS_AON_WER_LPCOMP
#define LL_AON_WKUP_LP2HP_REQ HPSYS_AON_WER_LP2HP_REQ
#define LL_AON_WKUP_LP2HP_IRQ HPSYS_AON_WER_LP2HP_IRQ
#define LL_AON_WKUP_PIN_ALL   HPSYS_AON_WSR_PIN_ALL
#define LL_AON_WKUP_AON       HPSYS_AON_WCR_AON

static inline void ll_aon_pm_force_sleep_set(HPSYS_AON_TypeDef *AONx)
{
    SET_BIT(AONx->PMR, HPSYS_AON_PMR_FORCE_SLEEP);
}

static inline void ll_aon_pm_force_sleep_clear(HPSYS_AON_TypeDef *AONx)
{
    CLEAR_BIT(AONx->PMR, HPSYS_AON_PMR_FORCE_SLEEP);
}

static inline void ll_aon_pm_set_mode(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    MODIFY_REG(AONx->PMR, HPSYS_AON_PMR_MODE,
               MAKE_REG_VAL(mode, HPSYS_AON_PMR_MODE_Msk, HPSYS_AON_PMR_MODE_Pos));
}

static inline uint32_t ll_aon_pm_get_mode(HPSYS_AON_TypeDef *AONx)
{
    return GET_REG_VAL2(AONx->PMR, HPSYS_AON_PMR_MODE);
}

static inline volatile uint32_t *ll_aon_cr_reg(HPSYS_AON_TypeDef *AONx, uint32_t pin)
{
    if (pin <= 7U) {
        return &AONx->CR1;
    }
    if (pin <= 17U) {
        return &AONx->CR2;
    }
    return NULL;
}

static inline void ll_aon_cfg_set_pin_mode(HPSYS_AON_TypeDef *AONx, uint32_t pin, uint32_t mode)
{
    volatile uint32_t *reg = ll_aon_cr_reg(AONx, pin);
    uint32_t pos;

    if (reg == NULL) {
        return;
    }
    pos = (pin <= 7U ? pin : (pin - 8U)) * 3U;
    MODIFY_REG(*reg, 0x7UL << pos, (mode & 0x7UL) << pos);
}

static inline void ll_aon_cfg_gtim_enable(HPSYS_AON_TypeDef *AONx)
{
    SET_BIT(AONx->CR1, HPSYS_AON_CR1_GTIM_EN);
}

static inline void ll_aon_cfg_gtim_disable(HPSYS_AON_TypeDef *AONx)
{
    CLEAR_BIT(AONx->CR1, HPSYS_AON_CR1_GTIM_EN);
}

static inline volatile uint32_t *ll_aon_req_reg(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    switch (mode) {
    case LL_AON_PM_LIGHT:
        return &AONx->LSCR;
    case LL_AON_PM_DEEP:
        return &AONx->DSCR;
    case LL_AON_PM_STANDBY:
        return &AONx->SBCR;
    case LL_AON_PM_ACTIVE:
    default:
        return &AONx->ACR;
    }
}

static inline uint32_t ll_aon_hxt48_is_ready(HPSYS_AON_TypeDef *AONx)
{
    return READ_BIT(AONx->ACR, HPSYS_AON_ACR_HXT48_RDY) != 0UL;
}

static inline uint32_t ll_aon_hrc48_is_ready(HPSYS_AON_TypeDef *AONx)
{
    return READ_BIT(AONx->ACR, HPSYS_AON_ACR_HRC48_RDY) != 0UL;
}

static inline void ll_aon_extpwr_req_set(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    SET_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_EXTPWR_REQ);
}

static inline void ll_aon_extpwr_req_clear(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    CLEAR_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_EXTPWR_REQ);
}

static inline void ll_aon_pwr_req_set(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    SET_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_PWR_REQ);
}

static inline void ll_aon_pwr_req_clear(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    CLEAR_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_PWR_REQ);
}

static inline void ll_aon_hxt48_req_set(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    SET_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_HXT48_REQ);
}

static inline void ll_aon_hxt48_req_clear(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    CLEAR_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_HXT48_REQ);
}

static inline void ll_aon_hrc48_req_set(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    SET_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_HRC48_REQ);
}

static inline void ll_aon_hrc48_req_clear(HPSYS_AON_TypeDef *AONx, uint32_t mode)
{
    CLEAR_BIT(*ll_aon_req_reg(AONx, mode), HPSYS_AON_ACR_HRC48_REQ);
}

static inline void ll_aon_wakeup_enable(HPSYS_AON_TypeDef *AONx, uint32_t mask)
{
    SET_BIT(AONx->WER, mask);
}

static inline void ll_aon_wakeup_disable(HPSYS_AON_TypeDef *AONx, uint32_t mask)
{
    CLEAR_BIT(AONx->WER, mask);
}

static inline uint32_t ll_aon_get_wakeup_status(HPSYS_AON_TypeDef *AONx)
{
    return READ_REG(AONx->WSR);
}

static inline uint32_t ll_aon_is_wakeup_pending(HPSYS_AON_TypeDef *AONx, uint32_t mask)
{
    return READ_BIT(AONx->WSR, mask) != 0UL;
}

static inline void ll_aon_clear_wakeup_flag(HPSYS_AON_TypeDef *AONx, uint32_t mask)
{
    WRITE_REG(AONx->WCR, mask);
}

static inline uint32_t ll_aon_issr_is_lp_active(HPSYS_AON_TypeDef *AONx)
{
    return READ_BIT(AONx->ISSR, HPSYS_AON_ISSR_LP_ACTIVE) != 0UL;
}

static inline void ll_aon_issr_hp_active_set(HPSYS_AON_TypeDef *AONx)
{
    SET_BIT(AONx->ISSR, HPSYS_AON_ISSR_HP_ACTIVE);
}

static inline void ll_aon_issr_hp_active_clear(HPSYS_AON_TypeDef *AONx)
{
    CLEAR_BIT(AONx->ISSR, HPSYS_AON_ISSR_HP_ACTIVE);
}

static inline void ll_aon_issr_hp2lp_req_set(HPSYS_AON_TypeDef *AONx)
{
    SET_BIT(AONx->ISSR, HPSYS_AON_ISSR_HP2LP_REQ);
}

static inline void ll_aon_issr_hp2lp_req_clear(HPSYS_AON_TypeDef *AONx)
{
    CLEAR_BIT(AONx->ISSR, HPSYS_AON_ISSR_HP2LP_REQ);
}

static inline uint32_t ll_aon_gtim_get_count(HPSYS_AON_TypeDef *AONx)
{
    return READ_REG(AONx->GTIMR);
}

static inline void ll_aon_set_reserve0(HPSYS_AON_TypeDef *AONx, uint32_t value)
{
    WRITE_REG(AONx->RESERVE0, value);
}

static inline uint32_t ll_aon_get_reserve0(HPSYS_AON_TypeDef *AONx)
{
    return READ_REG(AONx->RESERVE0);
}

static inline void ll_aon_set_reserve1(HPSYS_AON_TypeDef *AONx, uint32_t value)
{
    WRITE_REG(AONx->RESERVE1, value);
}

static inline uint32_t ll_aon_get_reserve1(HPSYS_AON_TypeDef *AONx)
{
    return READ_REG(AONx->RESERVE1);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_HPSYS_AON_H */
