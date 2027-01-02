/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Adapted from SiFli-SDK drivers/cmsis/sf32lb58x/register.h.
 * HPSYS peripherals reside at 0x40000000 and LPSYS/PMU/RTC peripherals at
 * 0x50000000. The SDK supplies CMSIS-Core, clock, and image layout. */
#ifndef SF_LL_SF32LB58X_REGISTER_H
#define SF_LL_SF32LB58X_REGISTER_H

#include "components/cmsis/cm33.h"

#include "../common/cmsis_utils.h"
#include "../common/btim.h"
#include "../common/crc.h"
#include "../common/gpt.h"
#include "../common/lptim.h"
#include "../common/usart.h"

#include "regs/aes_acc.h"
#include "regs/atim.h"
#include "regs/audcodec_hp.h"
#include "regs/audprc.h"
#include "regs/bt_mac.h"
#include "regs/bt_phy.h"
#include "regs/bt_rfc.h"
#include "regs/dmac.h"
#include "regs/dsi_host.h"
#include "regs/dsi_phy.h"
#include "regs/efusec.h"
#include "regs/epic.h"
#include "regs/extdma.h"
#include "regs/ezip.h"
#include "regs/gpadc.h"
#include "regs/gpio1.h"
#include "regs/gpio2.h"
#include "regs/hpsys_aon.h"
#include "regs/hpsys_cfg.h"
#include "regs/hpsys_pinmux.h"
#include "regs/hpsys_rcc.h"
#include "regs/i2c.h"
#include "regs/i2s.h"
#include "regs/lcd_if.h"
#include "regs/lpsys_aon.h"
#include "regs/lpsys_cfg.h"
#include "regs/lpsys_pinmux.h"
#include "regs/lpsys_rcc.h"
#include "regs/mailbox1.h"
#include "regs/mailbox2.h"
#include "regs/mpi.h"
#include "regs/patch.h"
#include "regs/pdm.h"
#include "regs/pmuc.h"
#include "regs/ptc.h"
#include "regs/rtc.h"
#include "regs/sdhci.h"
#include "regs/sdmmc.h"
#include "regs/spi.h"
#include "regs/trng.h"
#include "regs/usbc.h"
#include "regs/wdt.h"

/* HPSYS peripherals (0x40000000) */
#define HPSYS_RCC_BASE   0x40000000UL
#define DMAC1_BASE       0x40001000UL
#define MAILBOX1_BASE    0x40002000UL
#define PINMUX1_BASE     0x40003000UL
#define USART1_BASE      0x40004000UL
#define USART2_BASE      0x40005000UL
#define EZIP1_BASE       0x40006000UL
#define EPIC_BASE        0x40007000UL
#define LCDC1_BASE       0x40008000UL
#define I2S1_BASE        0x40009000UL
#define I2S2_BASE        0x4000a000UL
#define HPSYS_CFG_BASE   0x4000b000UL
#define EFUSEC_BASE      0x4000c000UL
#define AES_BASE         0x4000d000UL
#define TRNG_BASE        0x4000f000UL
#define GPTIM1_BASE      0x40010000UL
#define GPTIM2_BASE      0x40011000UL
#define BTIM1_BASE       0x40012000UL
#define BTIM2_BASE       0x40013000UL
#define WDT1_BASE        0x40014000UL
#define SPI1_BASE        0x40015000UL
#define SPI2_BASE        0x40016000UL
#define EXTDMA_BASE      0x40017000UL
#define DMAC2_BASE       0x40018000UL
#define PDM1_BASE        0x4001a000UL
#define PDM2_BASE        0x4001b000UL
#define I2C1_BASE        0x4001c000UL
#define I2C2_BASE        0x4001d000UL
#define DSI_HOST_BASE    0x4001e000UL
#define DSI_PHY_BASE     0x4001f000UL
#define PTC1_BASE        0x40020000UL
#define I2C3_BASE        0x40022000UL
#define ATIM1_BASE       0x40023000UL
#define ATIM2_BASE       0x40024000UL
#define AUDPRC_BASE      0x40025000UL
#define AUDCODEC_HP_BASE 0x40026000UL
#define USART3_BASE      0x40029000UL
#define I2C4_BASE        0x4002f000UL
#define HPSYS_AON_BASE   0x40040000UL
#define LPTIM1_BASE      0x40041000UL
#define GPIO1_BASE       0x40080000UL
#define MPI1_BASE        0x40081000UL
#define MPI2_BASE        0x40082000UL
#define MPI3_BASE        0x40083000UL
#define MPI4_BASE        0x40084000UL
#define SDMMC1_BASE      0x40085000UL
#define SDMMC2_BASE      0x40086000UL
#define SDHCI1_BASE      SDMMC1_BASE
#define SDHCI2_BASE      SDMMC2_BASE
#define USBC_BASE        0x40087000UL
#define CRC1_BASE        0x4008b000UL
#define EPIC_RAM_BASE    0x40090000UL

/* LPSYS and always-on peripherals (0x50000000) */
#define LPSYS_RCC_BASE   0x50000000UL
#define DMAC3_BASE       0x50001000UL
#define MAILBOX2_BASE    0x50002000UL
#define PINMUX2_BASE     0x50003000UL
#define PATCH_BASE       0x50004000UL
#define USART4_BASE      0x50005000UL
#define USART5_BASE      0x50006000UL
#define USART6_BASE      0x50007000UL
#define WDT2_BASE        0x5000b000UL
#define LPSYS_CFG_BASE   0x5000f000UL
#define BTIM3_BASE       0x50013000UL
#define BTIM4_BASE       0x50014000UL
#define GPADC_BASE       0x50016000UL
#define PTC2_BASE        0x5001b000UL
#define LCDC2_BASE       0x5001c000UL
#define LPSYS_AON_BASE   0x50040000UL
#define LPTIM2_BASE      0x50041000UL
#define LPTIM3_BASE      0x50042000UL
#define PMUC_BASE        0x5004a000UL
#define RTC_BASE         0x5004b000UL
#define IWDT_BASE        0x5004c000UL
#define GPIO2_BASE       0x50080000UL
#define MPI5_BASE        0x50081000UL
#define BT_RFC_MEM_BASE  0x50082000UL
#define BT_RFC_REG_BASE  0x50082800UL
#define BT_PHY_BASE      0x50084000UL
#define CRC2_BASE        0x50085000UL
#define BT_MAC_BASE      0x50090000UL

/* Peripheral register pointers */
#define hwp_hpsys_rcc   ((HPSYS_RCC_TypeDef *)HPSYS_RCC_BASE)
#define hwp_lpsys_rcc   ((LPSYS_RCC_TypeDef *)LPSYS_RCC_BASE)
#define hwp_dmac1       ((DMAC_TypeDef *)DMAC1_BASE)
#define hwp_dmac2       ((DMAC_TypeDef *)DMAC2_BASE)
#define hwp_dmac3       ((DMAC_TypeDef *)DMAC3_BASE)
#define hwp_mailbox1    ((MAILBOX1_TypeDef *)MAILBOX1_BASE)
#define hwp_mailbox2    ((MAILBOX2_TypeDef *)MAILBOX2_BASE)
#define hwp_pinmux1     ((HPSYS_PINMUX_TypeDef *)PINMUX1_BASE)
#define hwp_pinmux2     ((LPSYS_PINMUX_TypeDef *)PINMUX2_BASE)
#define hwp_usart1      ((USART_TypeDef *)USART1_BASE)
#define hwp_usart2      ((USART_TypeDef *)USART2_BASE)
#define hwp_usart3      ((USART_TypeDef *)USART3_BASE)
#define hwp_usart4      ((USART_TypeDef *)USART4_BASE)
#define hwp_usart5      ((USART_TypeDef *)USART5_BASE)
#define hwp_usart6      ((USART_TypeDef *)USART6_BASE)
#define hwp_ezip1       ((EZIP_TypeDef *)EZIP1_BASE)
#define hwp_epic        ((EPIC_TypeDef *)EPIC_BASE)
#define hwp_lcdc1       ((LCD_IF_TypeDef *)LCDC1_BASE)
#define hwp_lcdc2       ((LCD_IF_TypeDef *)LCDC2_BASE)
#define hwp_i2s1        ((I2S_TypeDef *)I2S1_BASE)
#define hwp_i2s2        ((I2S_TypeDef *)I2S2_BASE)
#define hwp_hpsys_cfg   ((HPSYS_CFG_TypeDef *)HPSYS_CFG_BASE)
#define hwp_lpsys_cfg   ((LPSYS_CFG_TypeDef *)LPSYS_CFG_BASE)
#define hwp_efusec      ((EFUSEC_TypeDef *)EFUSEC_BASE)
#define hwp_aes_acc     ((AES_ACC_TypeDef *)AES_BASE)
#define hwp_trng        ((TRNG_TypeDef *)TRNG_BASE)
#define hwp_gptim1      ((GPT_TypeDef *)GPTIM1_BASE)
#define hwp_gptim2      ((GPT_TypeDef *)GPTIM2_BASE)
#define hwp_btim1       ((BTIM_TypeDef *)BTIM1_BASE)
#define hwp_btim2       ((BTIM_TypeDef *)BTIM2_BASE)
#define hwp_btim3       ((BTIM_TypeDef *)BTIM3_BASE)
#define hwp_btim4       ((BTIM_TypeDef *)BTIM4_BASE)
#define hwp_wdt1        ((WDT_TypeDef *)WDT1_BASE)
#define hwp_wdt2        ((WDT_TypeDef *)WDT2_BASE)
#define hwp_iwdt        ((WDT_TypeDef *)IWDT_BASE)
#define hwp_spi1        ((SPI_TypeDef *)SPI1_BASE)
#define hwp_spi2        ((SPI_TypeDef *)SPI2_BASE)
#define hwp_extdma      ((EXTDMA_TypeDef *)EXTDMA_BASE)
#define hwp_pdm1        ((PDM_TypeDef *)PDM1_BASE)
#define hwp_pdm2        ((PDM_TypeDef *)PDM2_BASE)
#define hwp_i2c1        ((I2C_TypeDef *)I2C1_BASE)
#define hwp_i2c2        ((I2C_TypeDef *)I2C2_BASE)
#define hwp_i2c3        ((I2C_TypeDef *)I2C3_BASE)
#define hwp_i2c4        ((I2C_TypeDef *)I2C4_BASE)
#define hwp_dsi_host    ((DSI_HOST_TypeDef *)DSI_HOST_BASE)
#define hwp_dsi_phy     ((DSI_PHY_TypeDef *)DSI_PHY_BASE)
#define hwp_ptc1        ((PTC_TypeDef *)PTC1_BASE)
#define hwp_ptc2        ((PTC_TypeDef *)PTC2_BASE)
#define hwp_atim1       ((ATIM_TypeDef *)ATIM1_BASE)
#define hwp_atim2       ((ATIM_TypeDef *)ATIM2_BASE)
#define hwp_audprc      ((AUDPRC_TypeDef *)AUDPRC_BASE)
#define hwp_audcodec_hp ((AUDCODEC_HP_TypeDef *)AUDCODEC_HP_BASE)
#define hwp_hpsys_aon   ((HPSYS_AON_TypeDef *)HPSYS_AON_BASE)
#define hwp_lpsys_aon   ((LPSYS_AON_TypeDef *)LPSYS_AON_BASE)
#define hwp_lptim1      ((LPTIM_TypeDef *)LPTIM1_BASE)
#define hwp_lptim2      ((LPTIM_TypeDef *)LPTIM2_BASE)
#define hwp_lptim3      ((LPTIM_TypeDef *)LPTIM3_BASE)
#define hwp_gpio1       ((GPIO1_TypeDef *)GPIO1_BASE)
#define hwp_gpio2       ((GPIO2_TypeDef *)GPIO2_BASE)
#define hwp_mpi1        ((MPI_TypeDef *)MPI1_BASE)
#define hwp_mpi2        ((MPI_TypeDef *)MPI2_BASE)
#define hwp_mpi3        ((MPI_TypeDef *)MPI3_BASE)
#define hwp_mpi4        ((MPI_TypeDef *)MPI4_BASE)
#define hwp_mpi5        ((MPI_TypeDef *)MPI5_BASE)
#define hwp_sdmmc1      ((SDMMC_TypeDef *)SDMMC1_BASE)
#define hwp_sdmmc2      ((SDMMC_TypeDef *)SDMMC2_BASE)
#define hwp_usbc        ((USBC_TypeDef *)USBC_BASE)
#define hwp_crc1        ((CRC_TypeDef *)CRC1_BASE)
#define hwp_crc2        ((CRC_TypeDef *)CRC2_BASE)
#define hwp_pmuc        ((PMUC_TypeDef *)PMUC_BASE)
#define hwp_rtc         ((RTC_TypeDef *)RTC_BASE)
#define hwp_patch       ((PATCH_TypeDef *)PATCH_BASE)
#define hwp_gpadc       ((GPADC_TypeDef *)GPADC_BASE)
#define hwp_bt_rfc      ((BT_RFC_TypeDef *)BT_RFC_REG_BASE)
#define hwp_bt_phy      ((BT_PHY_TypeDef *)BT_PHY_BASE)
#define hwp_bt_mac      ((BT_MAC_TypeDef *)BT_MAC_BASE)

#ifdef SOC_BF0_LCPU
#define hwp_crc hwp_crc2
#else
#define hwp_crc hwp_crc1
#endif

#endif /* SF_LL_SF32LB58X_REGISTER_H */
