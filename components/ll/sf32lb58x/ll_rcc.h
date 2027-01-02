/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_RCC_H
#define __LL_RCC_H

#include <stddef.h>
#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_rcc.h
 * @brief Header-only low-level RCC (Reset & Clock Control) APIs for SF32LB58x.
 */

/*==============================================================================
 * Clock Source Selection Constants
 *============================================================================*/

#define LL_RCC_SYS_CLKSRC_HRC48 (0x0UL)
#define LL_RCC_SYS_CLKSRC_HXT48 (0x1UL)
#define LL_RCC_SYS_CLKSRC_DBL96 (0x2UL)
#define LL_RCC_SYS_CLKSRC_DLL1  (0x3UL)

#define LL_RCC_PERI_CLKSRC_HRC48 (0x0UL)
#define LL_RCC_PERI_CLKSRC_HXT48 (0x1UL)

#define LL_RCC_USB_CLKSRC_HPSYS (0x0UL)
#define LL_RCC_USB_CLKSRC_DLL2  (0x1UL)

#define LL_RCC_MPI_CLKSRC_PERI (0x0UL)
#define LL_RCC_MPI_CLKSRC_DLL1 (0x1UL)
#define LL_RCC_MPI_CLKSRC_DLL2 (0x2UL)
#define LL_RCC_MPI_CLKSRC_DLL3 (0x3UL)

#define LL_RCC_SDMMC_CLKSRC_HCLK (0x0UL)
#define LL_RCC_SDMMC_CLKSRC_DLL1 (0x1UL)
#define LL_RCC_SDMMC_CLKSRC_DLL2 (0x2UL)
#define LL_RCC_SDMMC_CLKSRC_DLL3 (0x3UL)

#define LL_RCC_SYS_LP_CLKSRC_DEFAULT (0x0UL)
#define LL_RCC_SYS_LP_CLKSRC_WDT     (0x1UL)

#define LL_RCC_DLL_STG_48M  (1U)
#define LL_RCC_DLL_STG_72M  (2U)
#define LL_RCC_DLL_STG_96M  (3U)
#define LL_RCC_DLL_STG_120M (4U)
#define LL_RCC_DLL_STG_144M (5U)
#define LL_RCC_DLL_STG_168M (6U)
#define LL_RCC_DLL_STG_192M (7U)
#define LL_RCC_DLL_STG_216M (8U)
#define LL_RCC_DLL_STG_240M (9U)
#define LL_RCC_DLL_STG_264M (10U)
#define LL_RCC_DLL_STG_288M (11U)
#define LL_RCC_DLL_STG_312M (12U)
#define LL_RCC_DLL_STG_336M (13U)
#define LL_RCC_DLL_STG_360M (14U)
#define LL_RCC_DLL_STG_384M (15U)

/*==============================================================================
 * Module Reset Control
 *============================================================================*/

#define LL_RCC_GROUP_1 (0U)
#define LL_RCC_GROUP_2 (1U)

static inline volatile uint32_t *ll_rcc_rstr_reg(HPSYS_RCC_TypeDef *rcc, uint32_t group)
{
    switch (group) {
    case LL_RCC_GROUP_1:
        return &rcc->RSTR1;
    case LL_RCC_GROUP_2:
        return &rcc->RSTR2;
    default:
        return NULL;
    }
}

static inline void ll_rcc_reset_module(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *rstr = ll_rcc_rstr_reg(rcc, group);

    if (rstr != NULL) {
        SET_BIT(*rstr, mask);
    }
}

static inline void ll_rcc_release_reset(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *rstr = ll_rcc_rstr_reg(rcc, group);

    if (rstr != NULL) {
        CLEAR_BIT(*rstr, mask);
    }
}

static inline uint32_t ll_rcc_is_module_in_reset(HPSYS_RCC_TypeDef *rcc, uint32_t group,
                                                 uint32_t mask)
{
    volatile uint32_t *rstr = ll_rcc_rstr_reg(rcc, group);

    return (rstr != NULL) ? (READ_BIT(*rstr, mask) != 0UL) : 0UL;
}

/*==============================================================================
 * Module Clock Enable Control
 * SF32LB58x has no ESRx/ECRx registers; atomic helpers guard ENRx RMW with PRIMASK.
 *============================================================================*/

static inline volatile uint32_t *ll_rcc_enr_reg(HPSYS_RCC_TypeDef *rcc, uint32_t group)
{
    switch (group) {
    case LL_RCC_GROUP_1:
        return &rcc->ENR1;
    case LL_RCC_GROUP_2:
        return &rcc->ENR2;
    default:
        return NULL;
    }
}

static inline void ll_rcc_enable_clock(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *enr = ll_rcc_enr_reg(rcc, group);

    if (enr != NULL) {
        SET_BIT(*enr, mask);
    }
}

static inline void ll_rcc_disable_clock(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *enr = ll_rcc_enr_reg(rcc, group);

    if (enr != NULL) {
        CLEAR_BIT(*enr, mask);
    }
}

static inline uint32_t ll_rcc_is_clock_enabled(HPSYS_RCC_TypeDef *rcc, uint32_t group,
                                               uint32_t mask)
{
    volatile uint32_t *enr = ll_rcc_enr_reg(rcc, group);

    return (enr != NULL) ? (READ_BIT(*enr, mask) != 0UL) : 0UL;
}

static inline void ll_rcc_set_enable_clock(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *enr = ll_rcc_enr_reg(rcc, group);

    if (enr != NULL) {
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        SET_BIT(*enr, mask);
        __set_PRIMASK(primask);
    }
}

static inline void ll_rcc_clear_enable_clock(HPSYS_RCC_TypeDef *rcc, uint32_t group, uint32_t mask)
{
    volatile uint32_t *enr = ll_rcc_enr_reg(rcc, group);

    if (enr != NULL) {
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        CLEAR_BIT(*enr, mask);
        __set_PRIMASK(primask);
    }
}

/*==============================================================================
 * Clock Source Selection (CSR)
 *============================================================================*/

static inline void ll_rcc_set_sys_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_SYS,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_SYS_Msk, HPSYS_RCC_CSR_SEL_SYS_Pos));
}

static inline uint32_t ll_rcc_get_sys_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_SYS);
}

static inline void ll_rcc_set_sys_lp_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_SYS_LP,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_SYS_LP_Msk, HPSYS_RCC_CSR_SEL_SYS_LP_Pos));
}

static inline uint32_t ll_rcc_get_sys_lp_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_SYS_LP);
}

static inline void ll_rcc_set_peri_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_PERI,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_PERI_Msk, HPSYS_RCC_CSR_SEL_PERI_Pos));
}

static inline uint32_t ll_rcc_get_peri_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_PERI);
}

static inline void ll_rcc_set_usb_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_USBC,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_USBC_Msk, HPSYS_RCC_CSR_SEL_USBC_Pos));
}

static inline uint32_t ll_rcc_get_usb_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_USBC);
}

static inline void ll_rcc_set_mpi1_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI1,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_MPI1_Msk, HPSYS_RCC_CSR_SEL_MPI1_Pos));
}

static inline uint32_t ll_rcc_get_mpi1_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI1);
}

static inline void ll_rcc_set_mpi2_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI2,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_MPI2_Msk, HPSYS_RCC_CSR_SEL_MPI2_Pos));
}

static inline uint32_t ll_rcc_get_mpi2_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI2);
}

static inline void ll_rcc_set_mpi3_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI3,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_MPI3_Msk, HPSYS_RCC_CSR_SEL_MPI3_Pos));
}

static inline uint32_t ll_rcc_get_mpi3_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI3);
}

static inline void ll_rcc_set_mpi4_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI4,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_MPI4_Msk, HPSYS_RCC_CSR_SEL_MPI4_Pos));
}

static inline uint32_t ll_rcc_get_mpi4_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_MPI4);
}

static inline void ll_rcc_set_sdmmc_clock_source(HPSYS_RCC_TypeDef *rcc, uint32_t src)
{
    MODIFY_REG(rcc->CSR, HPSYS_RCC_CSR_SEL_SDMMC,
               MAKE_REG_VAL(src, HPSYS_RCC_CSR_SEL_SDMMC_Msk, HPSYS_RCC_CSR_SEL_SDMMC_Pos));
}

static inline uint32_t ll_rcc_get_sdmmc_clock_source(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CSR, HPSYS_RCC_CSR_SEL_SDMMC);
}

/*==============================================================================
 * Clock Divider Configuration (CFGR / USBCR)
 *============================================================================*/

static inline void ll_rcc_set_ahb_div(HPSYS_RCC_TypeDef *rcc, uint32_t hdiv)
{
    MODIFY_REG(rcc->CFGR, HPSYS_RCC_CFGR_HDIV,
               MAKE_REG_VAL(hdiv, HPSYS_RCC_CFGR_HDIV_Msk, HPSYS_RCC_CFGR_HDIV_Pos));
}

static inline uint32_t ll_rcc_get_ahb_div(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CFGR, HPSYS_RCC_CFGR_HDIV);
}

static inline void ll_rcc_set_apb1_div(HPSYS_RCC_TypeDef *rcc, uint32_t pdiv1)
{
    MODIFY_REG(rcc->CFGR, HPSYS_RCC_CFGR_PDIV1,
               MAKE_REG_VAL(pdiv1, HPSYS_RCC_CFGR_PDIV1_Msk, HPSYS_RCC_CFGR_PDIV1_Pos));
}

static inline uint32_t ll_rcc_get_apb1_div(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CFGR, HPSYS_RCC_CFGR_PDIV1);
}

static inline void ll_rcc_set_apb2_div(HPSYS_RCC_TypeDef *rcc, uint32_t pdiv2)
{
    MODIFY_REG(rcc->CFGR, HPSYS_RCC_CFGR_PDIV2,
               MAKE_REG_VAL(pdiv2, HPSYS_RCC_CFGR_PDIV2_Msk, HPSYS_RCC_CFGR_PDIV2_Pos));
}

static inline uint32_t ll_rcc_get_apb2_div(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->CFGR, HPSYS_RCC_CFGR_PDIV2);
}

static inline void ll_rcc_set_usb_div(HPSYS_RCC_TypeDef *rcc, uint32_t div)
{
    MODIFY_REG(rcc->USBCR, HPSYS_RCC_USBCR_DIV,
               MAKE_REG_VAL(div, HPSYS_RCC_USBCR_DIV_Msk, HPSYS_RCC_USBCR_DIV_Pos));
}

static inline uint32_t ll_rcc_get_usb_div(HPSYS_RCC_TypeDef *rcc)
{
    return GET_REG_VAL2(rcc->USBCR, HPSYS_RCC_USBCR_DIV);
}

/*==============================================================================
 * DLL Control (DLL1CR / DLL2CR / DLL3CR)
 *============================================================================*/

#define LL_RCC_DLL_INDEX_1 (0U)
#define LL_RCC_DLL_INDEX_2 (1U)
#define LL_RCC_DLL_INDEX_3 (2U)

static inline volatile uint32_t *ll_rcc_dll_cr_reg(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    switch (idx) {
    case LL_RCC_DLL_INDEX_1:
        return &rcc->DLL1CR;
    case LL_RCC_DLL_INDEX_2:
        return &rcc->DLL2CR;
    case LL_RCC_DLL_INDEX_3:
        return &rcc->DLL3CR;
    default:
        return NULL;
    }
}

static inline uint32_t ll_rcc_dll_is_ready(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    return (cr != NULL) ? (READ_BIT(*cr, HPSYS_RCC_DLL1CR_READY) != 0UL) : 0UL;
}

static inline void ll_rcc_dll_set_out_div2(HPSYS_RCC_TypeDef *rcc, uint32_t idx, uint32_t div2)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    if (cr != NULL) {
        MODIFY_REG(*cr, HPSYS_RCC_DLL1CR_OUT_DIV2_EN,
                   MAKE_REG_VAL(div2, HPSYS_RCC_DLL1CR_OUT_DIV2_EN_Msk,
                                HPSYS_RCC_DLL1CR_OUT_DIV2_EN_Pos));
    }
}

static inline void ll_rcc_dll_set_in_div2(HPSYS_RCC_TypeDef *rcc, uint32_t idx, uint32_t div2)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    if (cr != NULL) {
        MODIFY_REG(*cr, HPSYS_RCC_DLL1CR_IN_DIV2_EN,
                   MAKE_REG_VAL(div2, HPSYS_RCC_DLL1CR_IN_DIV2_EN_Msk,
                                HPSYS_RCC_DLL1CR_IN_DIV2_EN_Pos));
    }
}

static inline void ll_rcc_dll_set_stg(HPSYS_RCC_TypeDef *rcc, uint32_t idx, uint32_t stg)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    if (cr != NULL) {
        MODIFY_REG(*cr, HPSYS_RCC_DLL1CR_STG,
                   MAKE_REG_VAL(stg, HPSYS_RCC_DLL1CR_STG_Msk, HPSYS_RCC_DLL1CR_STG_Pos));
    }
}

static inline uint32_t ll_rcc_dll_get_stg(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    return (cr != NULL) ? GET_REG_VAL2(*cr, HPSYS_RCC_DLL1CR_STG) : 0UL;
}

static inline void ll_rcc_dll_enable(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    if (cr != NULL) {
        SET_BIT(*cr, HPSYS_RCC_DLL1CR_EN);
    }
}

static inline void ll_rcc_dll_disable(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    volatile uint32_t *cr = ll_rcc_dll_cr_reg(rcc, idx);

    if (cr != NULL) {
        CLEAR_BIT(*cr, HPSYS_RCC_DLL1CR_EN);
    }
}

/*==============================================================================
 * HRC Calibration & Debug / Deep WFI
 *============================================================================*/

static inline uint32_t ll_rcc_hrc_is_calibration_done(HPSYS_RCC_TypeDef *rcc)
{
    return READ_BIT(rcc->HRCCAL1, HPSYS_RCC_HRCCAL1_CAL_DONE) ? 1UL : 0UL;
}

static inline void ll_rcc_hrc_start_calibration(HPSYS_RCC_TypeDef *rcc, uint16_t length)
{
    CLEAR_BIT(rcc->HRCCAL1, HPSYS_RCC_HRCCAL1_CAL_EN);
    MODIFY_REG(rcc->HRCCAL1, HPSYS_RCC_HRCCAL1_CAL_LENGTH,
               MAKE_REG_VAL(length, HPSYS_RCC_HRCCAL1_CAL_LENGTH_Msk,
                            HPSYS_RCC_HRCCAL1_CAL_LENGTH_Pos));
    SET_BIT(rcc->HRCCAL1, HPSYS_RCC_HRCCAL1_CAL_EN);
}

static inline void ll_rcc_hrc_get_calibration_result(HPSYS_RCC_TypeDef *rcc, uint16_t *hxt_cnt,
                                                     uint16_t *hrc_cnt)
{
    uint32_t reg = READ_REG(rcc->HRCCAL2);
    *hrc_cnt = (uint16_t)GET_REG_VAL2(reg, HPSYS_RCC_HRCCAL2_HRC_CNT);
    *hxt_cnt = (uint16_t)GET_REG_VAL2(reg, HPSYS_RCC_HRCCAL2_HXT_CNT);
}

static inline void ll_rcc_dbg_sysclk_swlp_enable(HPSYS_RCC_TypeDef *rcc)
{
    SET_BIT(rcc->DBGR, HPSYS_RCC_DBGR_SYSCLK_SWLP);
}

static inline void ll_rcc_dbg_sysclk_swlp_disable(HPSYS_RCC_TypeDef *rcc)
{
    CLEAR_BIT(rcc->DBGR, HPSYS_RCC_DBGR_SYSCLK_SWLP);
}

static inline void ll_rcc_dbg_sysclk_aon_enable(HPSYS_RCC_TypeDef *rcc)
{
    SET_BIT(rcc->DBGR, HPSYS_RCC_DBGR_SYSCLK_AON);
}

static inline void ll_rcc_dbg_sysclk_aon_disable(HPSYS_RCC_TypeDef *rcc)
{
    CLEAR_BIT(rcc->DBGR, HPSYS_RCC_DBGR_SYSCLK_AON);
}

/*==============================================================================
 * Clock Frequency Query
 *============================================================================*/

#define LL_RCC_HRC48_FREQ (48000000UL)
#define LL_RCC_HXT48_FREQ (48000000UL)
#define LL_RCC_DBL96_FREQ (96000000UL)

static inline uint32_t ll_rcc_get_dll_freq(HPSYS_RCC_TypeDef *rcc, uint32_t idx)
{
    volatile uint32_t *cr_reg = ll_rcc_dll_cr_reg(rcc, idx);
    uint32_t cr;
    uint32_t freq;

    if (cr_reg == NULL) {
        return 0UL;
    }
    cr = READ_REG(*cr_reg);
    if ((cr & HPSYS_RCC_DLL1CR_EN) == 0UL) {
        return 0UL;
    }
    freq = (GET_REG_VAL2(cr, HPSYS_RCC_DLL1CR_STG) + 1UL) * 24000000UL;
    if ((cr & HPSYS_RCC_DLL1CR_OUT_DIV2_EN) != 0UL) {
        freq /= 2UL;
    }
    return freq;
}

static inline uint32_t ll_rcc_get_sys_clock_freq(HPSYS_RCC_TypeDef *rcc)
{
    uint32_t src = ll_rcc_get_sys_clock_source(rcc);

    if (src == LL_RCC_SYS_CLKSRC_HXT48) {
        return LL_RCC_HXT48_FREQ;
    }
    if (src == LL_RCC_SYS_CLKSRC_DBL96) {
        return LL_RCC_DBL96_FREQ;
    }
    if (src == LL_RCC_SYS_CLKSRC_DLL1) {
        uint32_t stg = GET_REG_VAL2(rcc->DLL1CR, HPSYS_RCC_DLL1CR_STG);
        uint32_t freq = (stg + 1UL) * 24000000UL;
        if (READ_BIT(rcc->DLL1CR, HPSYS_RCC_DLL1CR_OUT_DIV2_EN)) {
            freq /= 2UL;
        }
        return freq;
    }
    return LL_RCC_HRC48_FREQ;
}

static inline uint32_t ll_rcc_get_hclk_freq(HPSYS_RCC_TypeDef *rcc)
{
    uint32_t hdiv = ll_rcc_get_ahb_div(rcc);
    uint32_t clk_sys = ll_rcc_get_sys_clock_freq(rcc);

    return (hdiv == 0UL) ? clk_sys : (clk_sys / hdiv);
}

static inline uint32_t ll_rcc_get_pclk_freq(HPSYS_RCC_TypeDef *rcc)
{
    uint32_t pdiv1 = GET_REG_VAL2(rcc->CFGR, HPSYS_RCC_CFGR_PDIV1);

    return ll_rcc_get_hclk_freq(rcc) / (1UL << pdiv1);
}

static inline uint32_t ll_rcc_get_pclk2_freq(HPSYS_RCC_TypeDef *rcc)
{
    uint32_t pdiv2 = GET_REG_VAL2(rcc->CFGR, HPSYS_RCC_CFGR_PDIV2);

    return ll_rcc_get_hclk_freq(rcc) / (1UL << pdiv2);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_RCC_H */
