/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_EZIP_H
#define __LL_EZIP_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @file ll_ezip.h
 * @brief Header-only low-level EZIP decoder APIs for SF32LB57x.
 */

/** Farthest distance of a match, in bytes. */
#define LL_EZIP_WINDOW_SIZE 2048U

/** Whether the module reset can stop a busy decoder. */
#define LL_EZIP_RESET_WHILE_BUSY 1U

/** @defgroup LL_EZIP_OUTPUT LL EZIP Output */
/** @{ */
#define LL_EZIP_OUTPUT_EPIC   0x0UL
#define LL_EZIP_OUTPUT_MEMORY EZIP_EZIP_PARA_OUT_SEL
/** @} */

/** @defgroup LL_EZIP_FLAG LL EZIP Status Flags */
/** @{ */
#define LL_EZIP_FLAG_END    EZIP_INT_STA_END_INT_STA   /**< The window is complete. */
#define LL_EZIP_FLAG_ROW    EZIP_INT_STA_ROW_ERR_STA   /**< Wrong length of a row. */
#define LL_EZIP_FLAG_BTYPE  EZIP_INT_STA_BTYPE_ERR_STA /**< Block without dynamic codes. */
#define LL_EZIP_FLAG_ETYPE  EZIP_INT_STA_ETYPE_ERR_STA /**< Unknown kind of stream. */
#define LL_EZIP_FLAG_FTYPE  EZIP_INT_STA_FTYPE_ERR_STA /**< Filter that needs a longer row memory. */
#define LL_EZIP_FLAG_WINDOW EZIP_INT_STA_WIND_ERR_STA  /**< Window above @ref LL_EZIP_WINDOW_SIZE. */
#define LL_EZIP_FLAG_CLOSED EZIP_INT_STA_AEZIP_INT_STA /**< The animation is closed. */
#define LL_EZIP_FLAG_ERRORS (LL_EZIP_FLAG_ROW | LL_EZIP_FLAG_BTYPE | LL_EZIP_FLAG_ETYPE | \
                             LL_EZIP_FLAG_FTYPE | LL_EZIP_FLAG_WINDOW)
/** @} */

/**
 * @brief Decoder configuration for one window of an image.
 */
typedef struct
{
    uint32_t source;      /**< Bus address of the stream, a multiple of 4. */
    uint32_t output;      /**< One of @ref LL_EZIP_OUTPUT. */
    uint32_t destination; /**< Bus address of the first pixel, a multiple of 4. The decoder writes
                               whole words. */
    uint32_t x;           /**< First column. */
    uint32_t y;           /**< First row. */
    uint32_t width;       /**< Columns, at least 1. */
    uint32_t height;      /**< Rows, at least 1. */
} ll_ezip_config_t;

/**
 * @brief Set the stream, the output and the window while the decoder is idle.
 * @param[in] EZIPx EZIP instance pointer.
 * @param[in] config Decoder configuration.
 */
static inline void ll_ezip_config(EZIP_TypeDef *EZIPx, const ll_ezip_config_t *config)
{
    WRITE_REG(EZIPx->EZIP_PARA, config->output);
    WRITE_REG(EZIPx->SRC_ADDR, config->source);
    WRITE_REG(EZIPx->DST_ADDR, config->destination);
    WRITE_REG(EZIPx->START_POINT, (config->x << EZIP_START_POINT_START_COL_Pos) |
                                      (config->y << EZIP_START_POINT_START_ROW_Pos));
    WRITE_REG(EZIPx->END_POINT,
              ((config->x + config->width - 1U) << EZIP_END_POINT_END_COL_Pos) |
                  ((config->y + config->height - 1U) << EZIP_END_POINT_END_ROW_Pos));
    WRITE_REG(EZIPx->GREY_PARA, EZIP_GREY_PARA_GREY_PARA_Msk);
}

/**
 * @brief Start to decode.
 * @param[in] EZIPx EZIP instance pointer.
 */
static inline void ll_ezip_start(EZIP_TypeDef *EZIPx)
{
    WRITE_REG(EZIPx->EZIP_CTRL, EZIP_EZIP_CTRL_EZIP_CTRL);
}

/**
 * @brief Check whether the decoder works on an image. Damaged streams can keep it busy forever.
 * @param[in] EZIPx EZIP instance pointer.
 * @return 1 while the decoder is busy, else 0.
 */
static inline uint32_t ll_ezip_is_busy(EZIP_TypeDef *EZIPx)
{
    return READ_BIT(EZIPx->EZIP_CTRL, EZIP_EZIP_CTRL_EZIP_CTRL) != 0U;
}

/**
 * @brief Open the animation at the source address. The decoder sets @ref LL_EZIP_FLAG_END once it
 *        has read the header of the frame. The next start decodes this frame.
 * @note Set the destination and the window for the frame before. The decoder reads any address that
 *       the table of the frames holds, so check the table first.
 * @param[in] EZIPx EZIP instance pointer.
 * @param[in] frame Number of the frame, from 0.
 */
static inline void ll_ezip_open_animation(EZIP_TypeDef *EZIPx, uint32_t frame)
{
    WRITE_REG(EZIPx->FRAME_START, frame + 1U);
    WRITE_REG(EZIPx->PLAY_START, 1U);
    WRITE_REG(EZIPx->AEZIP_CTRL, EZIP_AEZIP_CTRL_AEZIP_CTRL);
}

/**
 * @brief Close the animation. The decoder sets @ref LL_EZIP_FLAG_CLOSED once it leaves the source
 *        alone. It closes the animation on its own after the last frame of the last play.
 * @param[in] EZIPx EZIP instance pointer.
 */
static inline void ll_ezip_close_animation(EZIP_TypeDef *EZIPx)
{
    WRITE_REG(EZIPx->AEZIP_CTRL, 0U);
}

/**
 * @brief Check whether an animation is open.
 * @param[in] EZIPx EZIP instance pointer.
 * @return 1 for an open animation, else 0.
 */
static inline uint32_t ll_ezip_is_animation_open(EZIP_TypeDef *EZIPx)
{
    return READ_BIT(EZIPx->AEZIP_CTRL, EZIP_AEZIP_CTRL_AEZIP_CTRL) != 0U;
}

/**
 * @brief Select the flags that raise the interrupt. The status shows all flags in any case.
 * @param[in] EZIPx EZIP instance pointer.
 * @param[in] flags Combination of @ref LL_EZIP_FLAG, 0 for none.
 */
static inline void ll_ezip_set_it(EZIP_TypeDef *EZIPx, uint32_t flags)
{
    WRITE_REG(EZIPx->INT_EN, flags);
}

/**
 * @brief Get the status flags.
 * @param[in] EZIPx EZIP instance pointer.
 * @return Combination of @ref LL_EZIP_FLAG and other bits.
 */
static inline uint32_t ll_ezip_get_flags(EZIP_TypeDef *EZIPx)
{
    return READ_REG(EZIPx->INT_STA);
}

/**
 * @brief Clear all status flags.
 * @param[in] EZIPx EZIP instance pointer.
 */
static inline void ll_ezip_clear_flags(EZIP_TypeDef *EZIPx)
{
    WRITE_REG(EZIPx->INT_MASK, 0xFFFFFFFFUL);
    WRITE_REG(EZIPx->INT_STA, 0xFFFFFFFFUL);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_EZIP_H */
