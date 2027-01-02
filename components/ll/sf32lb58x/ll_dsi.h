/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_DSI_H
#define __LL_DSI_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_dsi.h
 * @brief Header-only low-level MIPI DSI Host & PHY APIs for SF32LB58x.
 */

/* MIPI DSI DCS packet data types */
#define LL_DSI_DCS_SHORT_PKT_WRITE_P0 0x05U
#define LL_DSI_DCS_SHORT_PKT_WRITE_P1 0x15U
#define LL_DSI_DCS_SHORT_PKT_READ     0x06U
#define LL_DSI_DCS_LONG_PKT_WRITE     0x39U
#define LL_DSI_GEN_SHORT_PKT_WRITE_P0 0x03U
#define LL_DSI_GEN_SHORT_PKT_WRITE_P1 0x13U
#define LL_DSI_GEN_SHORT_PKT_WRITE_P2 0x23U
#define LL_DSI_GEN_LONG_PKT_WRITE     0x29U
#define LL_DSI_MAX_RETURN_PKT_SIZE    0x37U

/* Video mode type (VMODE_CFG1.VMODE_TYPE) */
#define LL_DSI_VID_MODE_NB_PULSES 0x0UL
#define LL_DSI_VID_MODE_NB_EVENTS 0x1UL
#define LL_DSI_VID_MODE_BURST     0x2UL

/* DPI color coding (DPI_CFG1.FORMAT) */
#define LL_DSI_DPI_RGB565 0x0UL
#define LL_DSI_DPI_RGB666 0x3UL
#define LL_DSI_DPI_RGB888 0x5UL

static inline void ll_dsi_host_enable(DSI_HOST_TypeDef *host)
{
    SET_BIT(host->CTRL, DSI_HOST_CTRL_PU);
}

static inline void ll_dsi_host_disable(DSI_HOST_TypeDef *host)
{
    CLEAR_BIT(host->CTRL, DSI_HOST_CTRL_PU);
}

static inline void ll_dsi_host_set_esc_div(DSI_HOST_TypeDef *host, uint32_t esc_div,
                                           uint32_t timeout_div)
{
    MODIFY_REG(host->CTRL, DSI_HOST_CTRL_ESC_DIV | DSI_HOST_CTRL_TIMEOUT_DIV,
               MAKE_REG_VAL(esc_div, DSI_HOST_CTRL_ESC_DIV_Msk, DSI_HOST_CTRL_ESC_DIV_Pos) |
                   MAKE_REG_VAL(timeout_div, DSI_HOST_CTRL_TIMEOUT_DIV_Msk,
                                DSI_HOST_CTRL_TIMEOUT_DIV_Pos));
}

static inline void ll_dsi_host_set_command_mode(DSI_HOST_TypeDef *host)
{
    SET_BIT(host->MODE_CFG, DSI_HOST_MODE_CFG_CMD_VIDEO_SEL);
}

static inline void ll_dsi_host_set_video_mode(DSI_HOST_TypeDef *host)
{
    CLEAR_BIT(host->MODE_CFG, DSI_HOST_MODE_CFG_CMD_VIDEO_SEL);
}

static inline void ll_dsi_host_set_lanes(DSI_HOST_TypeDef *host, uint32_t lanes_minus_1)
{
    MODIFY_REG(host->PHY_CFG1, DSI_HOST_PHY_CFG1_NUM_ACT_LANE,
               MAKE_REG_VAL(lanes_minus_1, DSI_HOST_PHY_CFG1_NUM_ACT_LANE_Msk,
                            DSI_HOST_PHY_CFG1_NUM_ACT_LANE_Pos));
}

static inline uint32_t ll_dsi_host_is_phy_locked(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->PHY_STAT, DSI_HOST_PHY_STAT_LOCK) != 0UL;
}

static inline uint32_t ll_dsi_host_is_cmd_fifo_full(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_CMD_FULL) != 0UL;
}

static inline uint32_t ll_dsi_host_is_cmd_fifo_empty(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_CMD_EMPTY) != 0UL;
}

static inline uint32_t ll_dsi_host_is_wr_pld_full(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_WRPLD_FULL) != 0UL;
}

static inline uint32_t ll_dsi_host_is_wr_pld_empty(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_WRPLD_EMPTY) != 0UL;
}

static inline uint32_t ll_dsi_host_is_rd_pld_empty(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_RDPLD_EMPTY) != 0UL;
}

static inline uint32_t ll_dsi_host_is_rd_busy(DSI_HOST_TypeDef *host)
{
    return READ_BIT(host->CMD_PKT_STAT, DSI_HOST_CMD_PKT_STAT_COM_RDCMD_BUSY) != 0UL;
}

static inline void ll_dsi_host_write_packet_header(DSI_HOST_TypeDef *host, uint8_t vc,
                                                   uint8_t data_type, uint8_t low_byte,
                                                   uint8_t high_byte)
{
    WRITE_REG(host->COM_INTF,
              MAKE_REG_VAL(data_type, DSI_HOST_COM_INTF_DATA_TYPE_Msk,
                           DSI_HOST_COM_INTF_DATA_TYPE_Pos) |
                  MAKE_REG_VAL(vc, DSI_HOST_COM_INTF_VID_Msk, DSI_HOST_COM_INTF_VID_Pos) |
                  MAKE_REG_VAL(low_byte, DSI_HOST_COM_INTF_LOW_DATA_Msk,
                               DSI_HOST_COM_INTF_LOW_DATA_Pos) |
                  MAKE_REG_VAL(high_byte, DSI_HOST_COM_INTF_HIGH_DATA_Msk,
                               DSI_HOST_COM_INTF_HIGH_DATA_Pos));
}

static inline void ll_dsi_host_write_payload(DSI_HOST_TypeDef *host, uint32_t word)
{
    WRITE_REG(host->COM_PLD, word);
}

static inline uint32_t ll_dsi_host_read_payload(DSI_HOST_TypeDef *host)
{
    return READ_REG(host->COM_PLD);
}

static inline void ll_dsi_host_enter_cklane_hs(DSI_HOST_TypeDef *host)
{
    CLEAR_BIT(host->PHY_CTRL, DSI_HOST_PHY_CTRL_CKLANE_AUTO_CTRL);
    SET_BIT(host->PHY_CTRL, DSI_HOST_PHY_CTRL_CKLANE_HSTXREQ);
}

static inline void ll_dsi_host_exit_cklane_hs(DSI_HOST_TypeDef *host)
{
    CLEAR_BIT(host->PHY_CTRL, DSI_HOST_PHY_CTRL_CKLANE_HSTXREQ);
    SET_BIT(host->PHY_CTRL, DSI_HOST_PHY_CTRL_CKLANE_AUTO_CTRL);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_DSI_H */
