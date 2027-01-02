/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_EPIC_H
#define __LL_EPIC_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_epic.h
 * @brief Header-only low-level EPIC 2D accelerator APIs for SF32LB58x.
 */

static inline void ll_epic_reset(EPIC_TypeDef *epic)
{
    SET_BIT(epic->COMMAND, EPIC_COMMAND_RESET);
}

static inline void ll_epic_release_reset(EPIC_TypeDef *epic)
{
    CLEAR_BIT(epic->COMMAND, EPIC_COMMAND_RESET);
}

static inline void ll_epic_start(EPIC_TypeDef *epic)
{
    SET_BIT(epic->COMMAND, EPIC_COMMAND_START);
}

static inline uint32_t ll_epic_is_busy(EPIC_TypeDef *epic)
{
    return READ_BIT(epic->STATUS, EPIC_STATUS_IA_BUSY) != 0UL;
}

static inline uint32_t ll_epic_get_eof_status(EPIC_TypeDef *epic)
{
    return READ_BIT(epic->EOF_IRQ, EPIC_EOF_IRQ_IRQ_STATUS) != 0UL;
}

static inline void ll_epic_clear_eof_status(EPIC_TypeDef *epic)
{
    WRITE_REG(epic->EOF_IRQ, EPIC_EOF_IRQ_IRQ_STATUS);
}

/**
 * @brief Enable EPIC end-of-frame interrupt (EOF_IRQ_MASK = 1 unmasks EOF IRQ on SF32LB58x).
 * @param[in] epic EPIC instance pointer.
 */
static inline void ll_epic_enable_eof_irq(EPIC_TypeDef *epic)
{
    SET_BIT(epic->SETTING, EPIC_SETTING_EOF_IRQ_MASK);
}

/**
 * @brief Disable EPIC end-of-frame interrupt (EOF_IRQ_MASK = 0 masks EOF IRQ on SF32LB58x).
 * @param[in] epic EPIC instance pointer.
 */
static inline void ll_epic_disable_eof_irq(EPIC_TypeDef *epic)
{
    CLEAR_BIT(epic->SETTING, EPIC_SETTING_EOF_IRQ_MASK);
}

static inline void ll_epic_set_canvas_area(EPIC_TypeDef *epic, uint16_t x0, uint16_t y0,
                                           uint16_t x1, uint16_t y1)
{
    WRITE_REG(epic->CANVAS_TL_POS,
              MAKE_REG_VAL(x0, EPIC_CANVAS_TL_POS_X0_Msk, EPIC_CANVAS_TL_POS_X0_Pos) |
                  MAKE_REG_VAL(y0, EPIC_CANVAS_TL_POS_Y0_Msk, EPIC_CANVAS_TL_POS_Y0_Pos));
    WRITE_REG(epic->CANVAS_BR_POS,
              MAKE_REG_VAL(x1, EPIC_CANVAS_BR_POS_X1_Msk, EPIC_CANVAS_BR_POS_X1_Pos) |
                  MAKE_REG_VAL(y1, EPIC_CANVAS_BR_POS_Y1_Msk, EPIC_CANVAS_BR_POS_Y1_Pos));
}

/**
 * @brief Configure canvas background color and blending bypass.
 * @param[in] epic      EPIC instance pointer.
 * @param[in] r         Background red channel (0..255).
 * @param[in] g         Background green channel (0..255).
 * @param[in] b         Background blue channel (0..255).
 * @param[in] bg_bypass Non-zero to bypass canvas background blending (sets BG_BLENDING_BYPASS).
 */
static inline void ll_epic_set_canvas_bg(EPIC_TypeDef *epic, uint8_t r, uint8_t g, uint8_t b,
                                         uint32_t bg_bypass)
{
    WRITE_REG(epic->CANVAS_BG,
              MAKE_REG_VAL(b, EPIC_CANVAS_BG_BLUE_Msk, EPIC_CANVAS_BG_BLUE_Pos) |
                  MAKE_REG_VAL(g, EPIC_CANVAS_BG_GREEN_Msk, EPIC_CANVAS_BG_GREEN_Pos) |
                  MAKE_REG_VAL(r, EPIC_CANVAS_BG_RED_Msk, EPIC_CANVAS_BG_RED_Pos) |
                  (bg_bypass ? EPIC_CANVAS_BG_BG_BLENDING_BYPASS : 0UL));
}

static inline void ll_epic_set_output(EPIC_TypeDef *epic, uint32_t addr, uint32_t stride_bytes,
                                      uint32_t format)
{
    WRITE_REG(epic->AHB_MEM, addr);
    WRITE_REG(epic->AHB_STRIDE,
              MAKE_REG_VAL(stride_bytes, EPIC_AHB_STRIDE_OFFSET_Msk, EPIC_AHB_STRIDE_OFFSET_Pos));
    MODIFY_REG(epic->AHB_CTRL, EPIC_AHB_CTRL_O_FORMAT,
               MAKE_REG_VAL(format, EPIC_AHB_CTRL_O_FORMAT_Msk, EPIC_AHB_CTRL_O_FORMAT_Pos));
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_EPIC_H */
