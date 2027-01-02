/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_HPSYS_CFG_H
#define __LL_HPSYS_CFG_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_hpsys_cfg.h
 * @brief Header-only low-level HPSYS_CFG APIs for SF32LB58x.
 */

static inline uint32_t ll_cfg_get_boot_mode(HPSYS_CFG_TypeDef *CFGx)
{
    return READ_BIT(CFGx->BMR, HPSYS_CFG_BMR_BOOT_MODE) ? 1UL : 0UL;
}

static inline uint32_t ll_cfg_get_id(HPSYS_CFG_TypeDef *CFGx)
{
    return READ_REG(CFGx->IDR);
}

static inline uint32_t ll_cfg_get_series_id(HPSYS_CFG_TypeDef *CFGx)
{
    return GET_REG_VAL2(CFGx->IDR, HPSYS_CFG_IDR_SID);
}

static inline uint32_t ll_cfg_get_chip_id(HPSYS_CFG_TypeDef *CFGx)
{
    return GET_REG_VAL2(CFGx->IDR, HPSYS_CFG_IDR_CID);
}

static inline uint32_t ll_cfg_get_package_id(HPSYS_CFG_TypeDef *CFGx)
{
    return GET_REG_VAL2(CFGx->IDR, HPSYS_CFG_IDR_PID);
}

static inline uint32_t ll_cfg_get_revision_id(HPSYS_CFG_TypeDef *CFGx)
{
    return GET_REG_VAL2(CFGx->IDR, HPSYS_CFG_IDR_REVID);
}

static inline void ll_cfg_set_fkey_mode(HPSYS_CFG_TypeDef *CFGx, uint32_t mode)
{
    MODIFY_REG(CFGx->SCR, HPSYS_CFG_SCR_FKEY_MODE,
               MAKE_REG_VAL(mode, HPSYS_CFG_SCR_FKEY_MODE_Msk, HPSYS_CFG_SCR_FKEY_MODE_Pos));
}

static inline void ll_cfg_wdt1_reboot_set(HPSYS_CFG_TypeDef *CFGx)
{
    SET_BIT(CFGx->SYSCR, HPSYS_CFG_SYSCR_WDT1_REBOOT);
}

static inline void ll_cfg_wdt1_reboot_clear(HPSYS_CFG_TypeDef *CFGx)
{
    CLEAR_BIT(CFGx->SYSCR, HPSYS_CFG_SYSCR_WDT1_REBOOT);
}

static inline uint32_t ll_cfg_get_rtc_time(HPSYS_CFG_TypeDef *CFGx)
{
    return READ_REG(CFGx->RTC_TR);
}

static inline uint32_t ll_cfg_get_rtc_date(HPSYS_CFG_TypeDef *CFGx)
{
    return READ_REG(CFGx->RTC_DR);
}

static inline void ll_cfg_hpbg_enable(HPSYS_CFG_TypeDef *CFGx)
{
    SET_BIT(CFGx->CAU2_CR, HPSYS_CFG_CAU2_CR_HPBG_EN | HPSYS_CFG_CAU2_CR_HPBG_VDDPSW_EN);
}

static inline void ll_cfg_hpbg_disable(HPSYS_CFG_TypeDef *CFGx)
{
    CLEAR_BIT(CFGx->CAU2_CR, HPSYS_CFG_CAU2_CR_HPBG_EN | HPSYS_CFG_CAU2_CR_HPBG_VDDPSW_EN);
}

static inline uint32_t ll_cfg_get_sys_reserved(HPSYS_CFG_TypeDef *CFGx)
{
    return READ_REG(CFGx->SYS_RSVD);
}

static inline void ll_cfg_set_sys_reserved(HPSYS_CFG_TypeDef *CFGx, uint32_t value)
{
    WRITE_REG(CFGx->SYS_RSVD, value);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_HPSYS_CFG_H */
