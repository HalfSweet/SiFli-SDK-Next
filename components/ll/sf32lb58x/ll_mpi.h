/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LL_MPI_H
#define __LL_MPI_H

#include <stdint.h>
#include "register.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ll_mpi.h
 * @brief Header-only low-level Memory Parallel Interface (MPI) APIs for SF32LB58x.
 */

#define LL_MPI_PROTO_XCCELA_OPI    (0x0UL)
#define LL_MPI_PROTO_XCCELA_LEGACY (0x1UL)
#define LL_MPI_PROTO_HYPERRAM      (0x2UL)

#define LL_MPI_CS_1 (1UL)
#define LL_MPI_CS_2 (2UL)

#define LL_MPI_RB_SIZE_NONE      (0x0UL)
#define LL_MPI_RB_SIZE_16_BYTES  (0x1UL)
#define LL_MPI_RB_SIZE_32_BYTES  (0x2UL)
#define LL_MPI_RB_SIZE_64_BYTES  (0x3UL)
#define LL_MPI_RB_SIZE_128_BYTES (0x4UL)
#define LL_MPI_RB_SIZE_256_BYTES (0x5UL)

#define LL_MPI_FIFOCR_RX_CLR MPI_FIFOCR_RXCLR
#define LL_MPI_FIFOCR_TX_CLR MPI_FIFOCR_TXCLR

static inline void ll_mpi_abort(MPI_TypeDef *mpi)
{
    SET_BIT(mpi->CR, MPI_CR_ABORT);
}

static inline void ll_mpi_set_dual_flash_mode(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->CR, MPI_CR_DFM, en ? MPI_CR_DFM : 0UL);
}

static inline void ll_mpi_set_x16_mode(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->CR, MPI_CR_MX16, en ? MPI_CR_MX16 : 0UL);
}

static inline void ll_mpi_set_prefetch_enable(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->CR, MPI_CR_PREFE, en ? MPI_CR_PREFE : 0UL);
}

static inline void ll_mpi_set_opi_mode(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->CR, MPI_CR_OPIE, en ? MPI_CR_OPIE : 0UL);
}

static inline void ll_mpi_set_hardware_interface_enable(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->CR, MPI_CR_HWIFE, en ? MPI_CR_HWIFE : 0UL);
}

static inline void ll_mpi_set_protocol(MPI_TypeDef *mpi, uint32_t proto)
{
    uint32_t dcr_bits = 0UL;

    if (proto == LL_MPI_PROTO_XCCELA_LEGACY) {
        dcr_bits = MPI_DCR_XLEGACY;
    } else if (proto == LL_MPI_PROTO_HYPERRAM) {
        dcr_bits = MPI_DCR_HYPER;
    }
    MODIFY_REG(mpi->DCR, MPI_DCR_HYPER | MPI_DCR_XLEGACY, dcr_bits);
    SET_BIT(mpi->CR, MPI_CR_OPIE);
}

static inline void ll_mpi_set_dqs_enable(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->DCR, MPI_DCR_DQSE, en ? MPI_DCR_DQSE : 0UL);
}

static inline void ll_mpi_set_fix_latency(MPI_TypeDef *mpi, uint32_t en)
{
    MODIFY_REG(mpi->DCR, MPI_DCR_FIXLAT, en ? MPI_DCR_FIXLAT : 0UL);
}

static inline void ll_mpi_set_status_match_mode(MPI_TypeDef *mpi, uint32_t mode)
{
    MODIFY_REG(mpi->CR, MPI_CR_SMM, mode ? MPI_CR_SMM : 0UL);
}

static inline void ll_mpi_set_status_match_enable(MPI_TypeDef *mpi, uint32_t cs, uint32_t en)
{
    if (cs == LL_MPI_CS_1) {
        MODIFY_REG(mpi->CR, MPI_CR_SME1, en ? MPI_CR_SME1 : 0UL);
    } else if (cs == LL_MPI_CS_2) {
        MODIFY_REG(mpi->CR, MPI_CR_SME2, en ? MPI_CR_SME2 : 0UL);
    }
}

static inline void ll_mpi_enable_command2(MPI_TypeDef *mpi)
{
    SET_BIT(mpi->CR, MPI_CR_CMD2E);
}

static inline void ll_mpi_disable_command2(MPI_TypeDef *mpi)
{
    CLEAR_BIT(mpi->CR, MPI_CR_CMD2E);
}

static inline void ll_mpi_enable_dma(MPI_TypeDef *mpi)
{
    SET_BIT(mpi->CR, MPI_CR_DMAE);
}

static inline void ll_mpi_disable_dma(MPI_TypeDef *mpi)
{
    CLEAR_BIT(mpi->CR, MPI_CR_DMAE);
}

static inline void ll_mpi_enable(MPI_TypeDef *mpi)
{
    SET_BIT(mpi->CR, MPI_CR_EN);
}

static inline void ll_mpi_disable(MPI_TypeDef *mpi)
{
    CLEAR_BIT(mpi->CR, MPI_CR_EN);
}

static inline uint32_t ll_mpi_is_enabled(MPI_TypeDef *mpi)
{
    return READ_BIT(mpi->CR, MPI_CR_EN) ? 1UL : 0UL;
}

static inline uint32_t ll_mpi_read_data(MPI_TypeDef *mpi)
{
    return READ_REG(mpi->DR);
}

static inline void ll_mpi_write_data(MPI_TypeDef *mpi, uint32_t data)
{
    WRITE_REG(mpi->DR, data);
}

static inline void ll_mpi_set_cs_timing(MPI_TypeDef *mpi, uint32_t cslmax, uint32_t cslmin,
                                        uint32_t cshmin, uint32_t trcmin)
{
    MODIFY_REG(mpi->DCR,
               MPI_DCR_CSLMAX | MPI_DCR_CSLMIN | MPI_DCR_CSHMIN | MPI_DCR_TRCMIN,
               MAKE_REG_VAL(cslmax, MPI_DCR_CSLMAX_Msk, MPI_DCR_CSLMAX_Pos) |
                   MAKE_REG_VAL(cslmin, MPI_DCR_CSLMIN_Msk, MPI_DCR_CSLMIN_Pos) |
                   MAKE_REG_VAL(cshmin, MPI_DCR_CSHMIN_Msk, MPI_DCR_CSHMIN_Pos) |
                   MAKE_REG_VAL(trcmin, MPI_DCR_TRCMIN_Msk, MPI_DCR_TRCMIN_Pos));
}

static inline void ll_mpi_set_row_boundary_size(MPI_TypeDef *mpi, uint32_t size)
{
    MODIFY_REG(mpi->DCR, MPI_DCR_RBSIZE,
               MAKE_REG_VAL(size, MPI_DCR_RBSIZE_Msk, MPI_DCR_RBSIZE_Pos));
}

static inline void ll_mpi_set_clock_div(MPI_TypeDef *mpi, uint8_t div)
{
    MODIFY_REG(mpi->PSCLR, MPI_PSCLR_DIV, div);
}

static inline uint32_t ll_mpi_is_busy(MPI_TypeDef *mpi)
{
    return READ_BIT(mpi->SR, MPI_SR_BUSY) ? 1UL : 0UL;
}

static inline uint32_t ll_mpi_get_transfer_complete_flag(MPI_TypeDef *mpi)
{
    return READ_BIT(mpi->SR, MPI_SR_TCF) ? 1UL : 0UL;
}

static inline void ll_mpi_clear_transfer_complete_flag(MPI_TypeDef *mpi)
{
    WRITE_REG(mpi->SCR, MPI_SCR_TCFC);
}

static inline void ll_mpi_set_command(MPI_TypeDef *mpi, uint32_t cs, uint8_t cmd, uint32_t addr,
                                      uint8_t alt, uint8_t dummy, uint32_t len)
{
    if ((cs != LL_MPI_CS_1 && cs != LL_MPI_CS_2) || len == 0U) {
        return;
    }
    if (cs == LL_MPI_CS_1) {
        WRITE_REG(mpi->AR1, addr);
        WRITE_REG(mpi->ABR1, (uint32_t)alt);
        WRITE_REG(mpi->DLR1, MAKE_REG_VAL(len - 1U, MPI_DLR1_DLEN_Msk, MPI_DLR1_DLEN_Pos));
        MODIFY_REG(mpi->CCR1, MPI_CCR1_DCYC,
                   MAKE_REG_VAL(dummy, MPI_CCR1_DCYC_Msk, MPI_CCR1_DCYC_Pos));
        WRITE_REG(mpi->CMDR1, (uint32_t)cmd);
    } else {
        WRITE_REG(mpi->AR2, addr);
        WRITE_REG(mpi->ABR2, (uint32_t)alt);
        WRITE_REG(mpi->DLR2, MAKE_REG_VAL(len - 1U, MPI_DLR2_DLEN_Msk, MPI_DLR2_DLEN_Pos));
        MODIFY_REG(mpi->CCR2, MPI_CCR2_DCYC,
                   MAKE_REG_VAL(dummy, MPI_CCR2_DCYC_Msk, MPI_CCR2_DCYC_Pos));
        WRITE_REG(mpi->CMDR2, (uint32_t)cmd);
    }
}

static inline void ll_mpi_set_alt_bytes(MPI_TypeDef *mpi, uint32_t cs, uint32_t alt)
{
    if (cs == LL_MPI_CS_1) {
        WRITE_REG(mpi->ABR1, alt);
    } else if (cs == LL_MPI_CS_2) {
        WRITE_REG(mpi->ABR2, alt);
    }
}

static inline void ll_mpi_set_command_config(MPI_TypeDef *mpi, uint32_t cs, uint32_t imode,
                                             uint32_t admode, uint32_t adsize, uint32_t abmode,
                                             uint32_t absize, uint32_t dcyc, uint32_t dmode,
                                             uint32_t fmode)
{
    uint32_t ccr = MAKE_REG_VAL(imode, MPI_CCR1_IMODE_Msk, MPI_CCR1_IMODE_Pos) |
                   MAKE_REG_VAL(admode, MPI_CCR1_ADMODE_Msk, MPI_CCR1_ADMODE_Pos) |
                   MAKE_REG_VAL(adsize, MPI_CCR1_ADSIZE_Msk, MPI_CCR1_ADSIZE_Pos) |
                   MAKE_REG_VAL(abmode, MPI_CCR1_ABMODE_Msk, MPI_CCR1_ABMODE_Pos) |
                   MAKE_REG_VAL(absize, MPI_CCR1_ABSIZE_Msk, MPI_CCR1_ABSIZE_Pos) |
                   MAKE_REG_VAL(dcyc, MPI_CCR1_DCYC_Msk, MPI_CCR1_DCYC_Pos) |
                   MAKE_REG_VAL(dmode, MPI_CCR1_DMODE_Msk, MPI_CCR1_DMODE_Pos) |
                   MAKE_REG_VAL(fmode, MPI_CCR1_FMODE_Msk, MPI_CCR1_FMODE_Pos);

    if (cs == LL_MPI_CS_1) {
        WRITE_REG(mpi->CCR1, ccr);
    } else if (cs == LL_MPI_CS_2) {
        WRITE_REG(mpi->CCR2, ccr);
    }
}

static inline void ll_mpi_set_ahb_write_command(MPI_TypeDef *mpi, uint8_t cmd)
{
    MODIFY_REG(mpi->HCMDR, MPI_HCMDR_WCMD,
               MAKE_REG_VAL(cmd, MPI_HCMDR_WCMD_Msk, MPI_HCMDR_WCMD_Pos));
}

static inline void ll_mpi_set_ahb_read_command(MPI_TypeDef *mpi, uint8_t cmd)
{
    MODIFY_REG(mpi->HCMDR, MPI_HCMDR_RCMD,
               MAKE_REG_VAL(cmd, MPI_HCMDR_RCMD_Msk, MPI_HCMDR_RCMD_Pos));
}

static inline void ll_mpi_set_ahb_alt_bytes(MPI_TypeDef *mpi, uint32_t alt)
{
    WRITE_REG(mpi->HRABR, alt);
}

static inline void ll_mpi_set_ahb_read_config(MPI_TypeDef *mpi, uint32_t ccr)
{
    const uint32_t valid_mask = MPI_HRCCR_DMODE | MPI_HRCCR_DCYC | MPI_HRCCR_ABSIZE |
                                MPI_HRCCR_ABMODE | MPI_HRCCR_ADSIZE | MPI_HRCCR_ADMODE |
                                MPI_HRCCR_IMODE;

    WRITE_REG(mpi->HRCCR, ccr & valid_mask);
}

static inline void ll_mpi_set_ahb_write_alt_bytes(MPI_TypeDef *mpi, uint32_t abyte)
{
    WRITE_REG(mpi->HWABR, abyte);
}

static inline void ll_mpi_set_ahb_write_config(MPI_TypeDef *mpi, uint32_t ccr)
{
    const uint32_t valid_mask = MPI_HWCCR_DMODE | MPI_HWCCR_DCYC | MPI_HWCCR_ABSIZE |
                                MPI_HWCCR_ABMODE | MPI_HWCCR_ADSIZE | MPI_HWCCR_ADMODE |
                                MPI_HWCCR_IMODE;

    WRITE_REG(mpi->HWCCR, ccr & valid_mask);
}

static inline void ll_mpi_flush_fifo(MPI_TypeDef *mpi)
{
    uint32_t fifocr = READ_REG(mpi->FIFOCR) & MPI_FIFOCR_TXSLOTS;

    WRITE_REG(mpi->FIFOCR, fifocr | LL_MPI_FIFOCR_RX_CLR | LL_MPI_FIFOCR_TX_CLR);
}

static inline void ll_mpi_set_dqs_delay(MPI_TypeDef *mpi, uint32_t dly)
{
    MODIFY_REG(mpi->MISCR, MPI_MISCR_DQSDLY | MPI_MISCR_DQSDLYU,
               MAKE_REG_VAL(dly & 0xFUL, MPI_MISCR_DQSDLY_Msk, MPI_MISCR_DQSDLY_Pos) |
                   MAKE_REG_VAL((dly >> 4) & 0xFUL, MPI_MISCR_DQSDLYU_Msk, MPI_MISCR_DQSDLYU_Pos));
}

static inline void ll_mpi_set_sck_delay(MPI_TypeDef *mpi, uint32_t dly)
{
    MODIFY_REG(mpi->MISCR, MPI_MISCR_SCKDLY | MPI_MISCR_SCKDLYU | MPI_MISCR_SCKINV,
               MAKE_REG_VAL(dly & 0xFUL, MPI_MISCR_SCKDLY_Msk, MPI_MISCR_SCKDLY_Pos) |
                   MAKE_REG_VAL((dly >> 4) & 0xFUL, MPI_MISCR_SCKDLYU_Msk, MPI_MISCR_SCKDLYU_Pos));
}

static inline void ll_mpi_set_rx_delay(MPI_TypeDef *mpi, uint32_t dly, uint32_t inv)
{
    MODIFY_REG(mpi->MISCR, MPI_MISCR_RXCLKDLY | MPI_MISCR_RXCLKINV,
               MAKE_REG_VAL(dly, MPI_MISCR_RXCLKDLY_Msk, MPI_MISCR_RXCLKDLY_Pos) |
                   (inv ? MPI_MISCR_RXCLKINV : 0UL));
}

static inline void ll_mpi_set_comm_interval(MPI_TypeDef *mpi, uint32_t val)
{
    WRITE_REG(mpi->CIR, val & (MPI_CIR_INTERVAL2 | MPI_CIR_INTERVAL1));
}

static inline void ll_mpi_set_timing(MPI_TypeDef *mpi, uint32_t val)
{
    WRITE_REG(mpi->TIMR, val & MPI_TIMR_TIMEOUT);
}

static inline uint32_t ll_mpi_get_watchdog_timeout_flag(MPI_TypeDef *mpi)
{
    return READ_BIT(mpi->WDTR, MPI_WDTR_TOF) ? 1UL : 0UL;
}

static inline void ll_mpi_set_watchdog(MPI_TypeDef *mpi, uint32_t timeout)
{
    WRITE_REG(mpi->WDTR, timeout & MPI_WDTR_TIMEOUT);
}

#ifdef __cplusplus
}
#endif

#endif /* __LL_MPI_H */
