/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Adapted from SiFli-SDK 32afb7f63, drivers/cmsis/sf32lb57x/register.h.
 * The map covers LL and the radio controller. The SDK supplies CMSIS-Core,
 * the clock and the image layout. GPIO uses the numbered CMSIS types. */
#ifndef SF_LL_SF32LB57X_REGISTER_H
#define SF_LL_SF32LB57X_REGISTER_H

#include "components/cmsis/cm33.h"

#include "../common/cmsis_utils.h"
#include "../common/btim.h"
#include "../common/crc.h"
#include "../common/gpt.h"
#include "../common/lptim.h"
#include "../common/usart.h"

#include "regs/aes_acc.h"
#include "regs/atim.h"
#include "regs/audcodec.h"
#include "regs/audprc.h"
#include "regs/bt_mac.h"
#include "regs/bt_phy.h"
#include "regs/bt_rfc.h"
#include "regs/dmac.h"
#include "regs/efusec.h"
#include "regs/ezip.h"
#include "regs/gpadc.h"
#include "regs/gpdma.h"
#include "regs/gpio1.h"
#include "regs/hpsys_aon.h"
#include "regs/hpsys_cfg.h"
#include "regs/hpsys_pinmux.h"
#include "regs/hpsys_rcc.h"
#include "regs/i2c.h"
#include "regs/i2s.h"
#include "regs/lcd_if.h"
#include "regs/lpsys_aon.h"
#include "regs/lpsys_cfg.h"
#include "regs/lpsys_rcc.h"
#include "regs/mailbox1.h"
#include "regs/mailbox2.h"
#include "regs/mpi.h"
#include "regs/patch.h"
#include "regs/pdm.h"
#include "regs/pmuc.h"
#include "regs/ptc.h"
#include "regs/ptm.h"
#include "regs/rtc.h"
#include "regs/sd.h"
#include "regs/spi.h"
#include "regs/trng.h"
#include "regs/usbc_x.h"
#include "regs/wdt.h"

#define HPSYS_RCC_BASE         0x50000000
#define PINMUX1_BASE           0x50003000
#define ATIM1_BASE             0x50004000
#define ATIM2_BASE             0x50005000
#define EZIP1_BASE             0x50006000
#define LCDC1_BASE             0x50008000
#define I2S1_BASE              0x50009000
#define HPSYS_CFG_BASE         0x5000b000
#define EFUSEC_BASE            0x5000c000
#define AES_BASE               0x5000d000
#define TRNG_BASE              0x5000f000
#define MPI1_BASE              0x50041000
#define MPI2_BASE              0x50042000
#define MPI3_BASE              0x50043000
#define SDMMC1_BASE            0x50045000
#define SDMMC2_BASE            0x50046000
#define USBC_BASE              0x50047000
#define CRC1_BASE              0x50048000
#define DMAC1_BASE             0x50081000
#define GPDMA1_BASE            DMAC1_BASE
#define USART1_BASE            0x50084000
#define USART2_BASE            0x50085000
#define USART3_BASE            0x50086000
#define AUDPRC_BASE            0x50087000
#define AUDCODEC_BASE          0x50088000
#define I2S2_BASE              0x5008a000
#define GPTIM1_BASE            0x50090000
#define BTIM1_BASE             0x50092000
#define WDT1_BASE              0x50094000
#define SPI1_BASE              0x50095000
#define SPI2_BASE              0x50096000
#define PDM1_BASE              0x5009a000
#define PDM2_BASE              0x5009b000
#define I2C1_BASE              0x5009c000
#define I2C2_BASE              0x5009d000
#define I2C3_BASE              0x5009e000
#define I2C4_BASE              0x5009f000
#define GPIO1_BASE             0x500a0000
#define PTM1_BASE              0x500a1000
#define GPTIM2_BASE            0x500b0000
#define BTIM2_BASE             0x500b1000
#define GPADC_BASE             0x500b2000
#define HPSYS_AON_BASE         0x500c0000
#define LPTIM1_BASE            0x500c1000
#define LPTIM2_BASE            0x500c2000
#define PMUC_BASE              0x500ca000
#define RTC_BASE               0x500cb000
#define IWDT_BASE              0x500cc000
#define DMAC2_BASE             0x40001000
#define USART4_BASE            0x40005000
#define USART5_BASE            0x40006000
#define BTIM3_BASE             0x40009000
#define BTIM4_BASE             0x4000a000
#define PTC2_BASE              0x4000c000
#define WDT2_BASE              0x40041000
#define LPTIM3_BASE            0x40042000
#define MAILBOX1_BASE   0x50082000
#define MAILBOX2_BASE   0x40002000
#define LPSYS_RCC_BASE  0x40000000
#define LPSYS_AON_BASE  0x40040000
#define LPSYS_CFG_BASE  0x4000f000
#define PATCH_BASE      0x40004000
#define BT_RFC_MEM_BASE 0x40082000
#define BT_RFC_REG_BASE 0x40082800
#define BT_PHY_BASE     0x40084000
#define BT_MAC_BASE     0x40090000
#define CRC2_BASE              0x40085000

#define hwp_mailbox1  ((MAILBOX1_TypeDef *)MAILBOX1_BASE)
#define hwp_mailbox2  ((MAILBOX2_TypeDef *)MAILBOX2_BASE)
#define hwp_lpsys_rcc ((LPSYS_RCC_TypeDef *)LPSYS_RCC_BASE)
#define hwp_lpsys_aon ((LPSYS_AON_TypeDef *)LPSYS_AON_BASE)
#define hwp_lpsys_cfg ((LPSYS_CFG_TypeDef *)LPSYS_CFG_BASE)
#define hwp_patch     ((PATCH_TypeDef *)PATCH_BASE)
#define hwp_bt_rfc    ((BT_RFC_TypeDef *)BT_RFC_REG_BASE)
#define hwp_bt_phy    ((BT_PHY_TypeDef *)BT_PHY_BASE)
#define hwp_bt_mac    ((BT_MAC_TypeDef *)BT_MAC_BASE)
#define hwp_hpsys_rcc          ((HPSYS_RCC_TypeDef *)HPSYS_RCC_BASE)
#define hwp_gpdma1             ((GPDMA_TypeDef *)DMAC1_BASE)
#define hwp_dmac1              ((GPDMA_TypeDef *)DMAC1_BASE)
#define hwp_dmac2              ((DMAC_TypeDef *)DMAC2_BASE)
#define hwp_atim1              ((ATIM_TypeDef *)ATIM1_BASE)
#define hwp_atim2              ((ATIM_TypeDef *)ATIM2_BASE)
#define hwp_audprc             ((AUDPRC_TypeDef *)AUDPRC_BASE)
#define hwp_audcodec           ((AUDCODEC_TypeDef *)AUDCODEC_BASE)
#define hwp_gptim1             ((GPT_TypeDef *)GPTIM1_BASE)
#define hwp_gptim2             ((GPT_TypeDef *)GPTIM2_BASE)
#define hwp_btim1              ((BTIM_TypeDef *)BTIM1_BASE)
#define hwp_btim2              ((BTIM_TypeDef *)BTIM2_BASE)
#define hwp_btim3              ((BTIM_TypeDef *)BTIM3_BASE)
#define hwp_btim4              ((BTIM_TypeDef *)BTIM4_BASE)
#define hwp_spi1               ((SPI_TypeDef *)SPI1_BASE)
#define hwp_spi2               ((SPI_TypeDef *)SPI2_BASE)
#define hwp_usart1             ((USART_TypeDef *)USART1_BASE)
#define hwp_usart2             ((USART_TypeDef *)USART2_BASE)
#define hwp_usart3             ((USART_TypeDef *)USART3_BASE)
#define hwp_usart4             ((USART_TypeDef *)USART4_BASE)
#define hwp_usart5             ((USART_TypeDef *)USART5_BASE)
#define hwp_i2c1               ((I2C_TypeDef *)I2C1_BASE)
#define hwp_i2c2               ((I2C_TypeDef *)I2C2_BASE)
#define hwp_i2c3               ((I2C_TypeDef *)I2C3_BASE)
#define hwp_i2c4               ((I2C_TypeDef *)I2C4_BASE)
#define hwp_ptc2               ((PTC_TypeDef *)PTC2_BASE)
#define hwp_ptm1               ((PTM_TypeDef *)PTM1_BASE)
#define hwp_efusec             ((EFUSEC_TypeDef *)EFUSEC_BASE)
#define hwp_rtc                ((RTC_TypeDef *)RTC_BASE)
#define hwp_pmuc               ((PMUC_TypeDef *)PMUC_BASE)
#define hwp_mpi1               ((MPI_TypeDef *)MPI1_BASE)
#define hwp_mpi2               ((MPI_TypeDef *)MPI2_BASE)
#define hwp_mpi3               ((MPI_TypeDef *)MPI3_BASE)
#define hwp_lptim1             ((LPTIM_TypeDef *)LPTIM1_BASE)
#define hwp_lptim2             ((LPTIM_TypeDef *)LPTIM2_BASE)
#define hwp_lptim3             ((LPTIM_TypeDef *)LPTIM3_BASE)
#define hwp_hpsys_cfg          ((HPSYS_CFG_TypeDef *)HPSYS_CFG_BASE)
#define hwp_i2s1               ((I2S_TypeDef *)I2S1_BASE)
#define hwp_i2s2               ((I2S_TypeDef *)I2S2_BASE)
#define hwp_pdm1               ((PDM_TypeDef *)PDM1_BASE)
#define hwp_pdm2               ((PDM_TypeDef *)PDM2_BASE)
#define hwp_crc1               ((CRC_TypeDef *)CRC1_BASE)
#define hwp_crc2               ((CRC_TypeDef *)CRC2_BASE)
#define hwp_trng               ((TRNG_TypeDef *)TRNG_BASE)
#define hwp_ezip1              ((EZIP_TypeDef *)EZIP1_BASE)
#define hwp_lcdc1              ((LCD_IF_TypeDef *)LCDC1_BASE)
#define hwp_sdmmc1             ((SD_TypeDef *)SDMMC1_BASE)
#define hwp_sdmmc2             ((SD_TypeDef *)SDMMC2_BASE)
#define hwp_usbc               ((USBC_X_Typedef *)USBC_BASE)
#define hwp_aes_acc            ((AES_ACC_TypeDef *)AES_BASE)
#define hwp_gpio1              ((GPIO1_TypeDef *)GPIO1_BASE)
#define hwp_pinmux1            ((HPSYS_PINMUX_TypeDef *)PINMUX1_BASE)
#define hwp_hpsys_aon          ((HPSYS_AON_TypeDef *)HPSYS_AON_BASE)
#define hwp_gpadc              ((GPADC_TypeDef *)GPADC_BASE)
#define hwp_wdt1               ((WDT_TypeDef *)WDT1_BASE)
#define hwp_wdt2               ((WDT_TypeDef *)WDT2_BASE)
#define hwp_iwdt               ((WDT_TypeDef *)IWDT_BASE)

#ifdef SOC_BF0_LCPU
#define hwp_crc hwp_crc2
#else
#define hwp_crc hwp_crc1
#endif

#endif
