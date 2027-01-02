/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_RTC_H
#define __LL_RTC_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_rtc.h
 * @brief Header-only low-level RTC and PBR APIs for SF32LB58x.
 */

static inline uint32_t ll_rtc_get_time(RTC_TypeDef *rtc)
{
    return READ_REG(rtc->TR);
}

static inline uint32_t ll_rtc_get_time_shadow(HPSYS_CFG_TypeDef *cfg)
{
    return READ_REG(cfg->RTC_TR);
}

static inline void ll_rtc_set_time(RTC_TypeDef *rtc, uint8_t hh, uint8_t mm, uint8_t ss)
{
    uint32_t tr =
        ((uint32_t)(hh / 10U) << RTC_TR_HT_Pos) | ((uint32_t)(hh % 10U) << RTC_TR_HU_Pos) |
        ((uint32_t)(mm / 10U) << RTC_TR_MNT_Pos) | ((uint32_t)(mm % 10U) << RTC_TR_MNU_Pos) |
        ((uint32_t)(ss / 10U) << RTC_TR_ST_Pos) | ((uint32_t)(ss % 10U) << RTC_TR_SU_Pos);
    WRITE_REG(rtc->TR, tr);
}

static inline uint32_t ll_rtc_get_subsecond(RTC_TypeDef *rtc)
{
    return GET_REG_VAL2(rtc->TR, RTC_TR_SS);
}

static inline void ll_rtc_set_subsecond(RTC_TypeDef *rtc, uint32_t subsec)
{
    MODIFY_REG(rtc->TR, RTC_TR_SS, MAKE_REG_VAL(subsec, RTC_TR_SS_Msk, RTC_TR_SS_Pos));
}

static inline uint32_t ll_rtc_get_date(RTC_TypeDef *rtc)
{
    return READ_REG(rtc->DR);
}

static inline uint32_t ll_rtc_get_date_shadow(HPSYS_CFG_TypeDef *cfg)
{
    return READ_REG(cfg->RTC_DR);
}

static inline void ll_rtc_century_set(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->DR, RTC_DR_CB);
}

static inline void ll_rtc_century_clear(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->DR, RTC_DR_CB);
}

static inline void ll_rtc_set_date(RTC_TypeDef *rtc, uint8_t yy, uint8_t mm, uint8_t dd, uint8_t wd)
{
    uint32_t dr =
        ((uint32_t)(yy / 10U) << RTC_DR_YT_Pos) | ((uint32_t)(yy % 10U) << RTC_DR_YU_Pos) |
        ((uint32_t)(wd) << RTC_DR_WD_Pos) | ((uint32_t)(mm / 10U) << RTC_DR_MT_Pos) |
        ((uint32_t)(mm % 10U) << RTC_DR_MU_Pos) | ((uint32_t)(dd / 10U) << RTC_DR_DT_Pos) |
        ((uint32_t)(dd % 10U) << RTC_DR_DU_Pos);
    MODIFY_REG(rtc->DR,
               RTC_DR_YT | RTC_DR_YU | RTC_DR_WD | RTC_DR_MT | RTC_DR_MU | RTC_DR_DT | RTC_DR_DU,
               dr);
}

static inline void ll_rtc_enable_wakeup_interrupt(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->CR, RTC_CR_WUTIE);
}

static inline void ll_rtc_disable_wakeup_interrupt(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->CR, RTC_CR_WUTIE);
}

static inline void ll_rtc_enable_alarm_interrupt(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->CR, RTC_CR_ALRMIE);
}

static inline void ll_rtc_disable_alarm_interrupt(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->CR, RTC_CR_ALRMIE);
}

static inline void ll_rtc_enable_wakeup(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->CR, RTC_CR_WUTE);
}

static inline void ll_rtc_disable_wakeup(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->CR, RTC_CR_WUTE);
}

static inline void ll_rtc_enable_alarm(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->CR, RTC_CR_ALRME);
}

static inline void ll_rtc_disable_alarm(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->CR, RTC_CR_ALRME);
}

static inline void ll_rtc_set_time_format_24h(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->CR, RTC_CR_FMT);
}

static inline void ll_rtc_set_time_format_12h(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->CR, RTC_CR_FMT);
}

static inline uint32_t ll_rtc_is_bypass_shadow(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->CR, RTC_CR_BYPSHAD) != 0UL;
}

static inline void ll_rtc_enter_init_mode(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->ISR, RTC_ISR_INIT);
    while (!READ_BIT(rtc->ISR, RTC_ISR_INITF)) {
    }
}

static inline void ll_rtc_exit_init_mode(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->ISR, RTC_ISR_INIT);
}

static inline uint32_t ll_rtc_is_initialized(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->ISR, RTC_ISR_INITS) ? 1UL : 0UL;
}

static inline void ll_rtc_wait_sync(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->ISR, RTC_ISR_RSF);
    while (!READ_BIT(rtc->ISR, RTC_ISR_RSF)) {
    }
}

static inline uint32_t ll_rtc_get_wakeup_flag(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->ISR, RTC_ISR_WUTF) ? 1UL : 0UL;
}

static inline void ll_rtc_clear_wakeup_flag(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->ISR, RTC_ISR_WUTF);
}

static inline uint32_t ll_rtc_is_wakeup_write_allowed(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->ISR, RTC_ISR_WUTWF) ? 1UL : 0UL;
}

static inline uint32_t ll_rtc_get_alarm_flag(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->ISR, RTC_ISR_ALRMF) ? 1UL : 0UL;
}

static inline void ll_rtc_clear_alarm_flag(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->ISR, RTC_ISR_ALRMF);
}

static inline uint32_t ll_rtc_is_alarm_write_allowed(RTC_TypeDef *rtc)
{
    return READ_BIT(rtc->ISR, RTC_ISR_ALRMWF) ? 1UL : 0UL;
}

static inline void ll_rtc_set_prescaler(RTC_TypeDef *rtc, uint8_t diva_int, uint16_t divb)
{
    MODIFY_REG(rtc->PSCLR, RTC_PSCLR_DIVA_INT,
               MAKE_REG_VAL(diva_int, RTC_PSCLR_DIVA_INT_Msk, RTC_PSCLR_DIVA_INT_Pos));
    MODIFY_REG(rtc->PSCLR, RTC_PSCLR_DIVB,
               MAKE_REG_VAL(divb, RTC_PSCLR_DIVB_Msk, RTC_PSCLR_DIVB_Pos));
}

static inline void ll_rtc_set_prescaler_frac(RTC_TypeDef *rtc, uint32_t frac)
{
    MODIFY_REG(rtc->PSCLR, RTC_PSCLR_DIVA_FRAC,
               MAKE_REG_VAL(frac, RTC_PSCLR_DIVA_FRAC_Msk, RTC_PSCLR_DIVA_FRAC_Pos));
}

static inline void ll_rtc_set_wakeup_timer(RTC_TypeDef *rtc, uint32_t wut)
{
    MODIFY_REG(rtc->WUTR, RTC_WUTR_WUT, MAKE_REG_VAL(wut, RTC_WUTR_WUT_Msk, RTC_WUTR_WUT_Pos));
}

static inline uint32_t ll_rtc_get_wakeup_timer(RTC_TypeDef *rtc)
{
    return GET_REG_VAL2(rtc->WUTR, RTC_WUTR_WUT);
}

static inline uint32_t ll_rtc_get_alarm(RTC_TypeDef *rtc)
{
    return READ_REG(rtc->ALRMTR);
}

static inline void ll_rtc_set_alarm(RTC_TypeDef *rtc, uint8_t hh, uint8_t mm, uint8_t ss)
{
    while (!READ_BIT(rtc->ISR, RTC_ISR_ALRMWF)) {
        CLEAR_BIT(rtc->CR, RTC_CR_ALRME);
    }
    uint32_t tr = ((uint32_t)(hh / 10U) << RTC_ALRMTR_HT_Pos) |
                  ((uint32_t)(hh % 10U) << RTC_ALRMTR_HU_Pos) |
                  ((uint32_t)(mm / 10U) << RTC_ALRMTR_MNT_Pos) |
                  ((uint32_t)(mm % 10U) << RTC_ALRMTR_MNU_Pos) |
                  ((uint32_t)(ss / 10U) << RTC_ALRMTR_ST_Pos) |
                  ((uint32_t)(ss % 10U) << RTC_ALRMTR_SU_Pos);
    WRITE_REG(rtc->ALRMTR, tr);
    MODIFY_REG(rtc->ALRMDR,
               RTC_ALRMDR_MSKS | RTC_ALRMDR_MSKMN | RTC_ALRMDR_MSKH | RTC_ALRMDR_MSKD |
                   RTC_ALRMDR_MSKM | RTC_ALRMDR_MSKWD,
               RTC_ALRMDR_MSKD | RTC_ALRMDR_MSKM | RTC_ALRMDR_MSKWD);
}

static inline void ll_rtc_set_alarm_mask(RTC_TypeDef *rtc, uint32_t mask)
{
    MODIFY_REG(rtc->ALRMDR,
               RTC_ALRMDR_MSKSS | RTC_ALRMDR_MSKS | RTC_ALRMDR_MSKMN | RTC_ALRMDR_MSKH |
                   RTC_ALRMDR_MSKD | RTC_ALRMDR_MSKM | RTC_ALRMDR_MSKWD,
               mask);
}

static inline void ll_rtc_set_alarm_date(RTC_TypeDef *rtc, uint8_t wd, uint8_t mm, uint8_t dd)
{
    uint32_t dr = ((uint32_t)(wd) << RTC_ALRMDR_WD_Pos) |
                  ((uint32_t)(mm / 10U) << RTC_ALRMDR_MT_Pos) |
                  ((uint32_t)(mm % 10U) << RTC_ALRMDR_MU_Pos) |
                  ((uint32_t)(dd / 10U) << RTC_ALRMDR_DT_Pos) |
                  ((uint32_t)(dd % 10U) << RTC_ALRMDR_DU_Pos);
    MODIFY_REG(rtc->ALRMDR,
               RTC_ALRMDR_WD | RTC_ALRMDR_MT | RTC_ALRMDR_MU | RTC_ALRMDR_DT | RTC_ALRMDR_DU, dr);
}

static inline void ll_rtc_write_backup(RTC_TypeDef *rtc, uint32_t idx, uint32_t val)
{
    if (idx < 32U) {
        (&rtc->BKP0R)[idx] = val;
    }
}

static inline uint32_t ll_rtc_read_backup(RTC_TypeDef *rtc, uint32_t idx)
{
    return (idx < 32U) ? (&rtc->BKP0R)[idx] : 0UL;
}

static inline void ll_rtc_enable_write_protection(RTC_TypeDef *rtc)
{
    (void)rtc;
}

static inline void ll_rtc_disable_write_protection(RTC_TypeDef *rtc)
{
    (void)rtc;
}

/* Force PBR0 high (used on SF32LB58x boards to enable the 1.8V SiP PSRAM rail). */
static inline void ll_rtc_pbr0_force1_enable(RTC_TypeDef *rtc)
{
    SET_BIT(rtc->PBR0R, RTC_PBR0R_FORCE1);
}

static inline void ll_rtc_pbr0_force1_disable(RTC_TypeDef *rtc)
{
    CLEAR_BIT(rtc->PBR0R, RTC_PBR0R_FORCE1);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_RTC_H */
