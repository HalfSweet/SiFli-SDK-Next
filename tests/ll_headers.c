/* An LL consumer should need no HAL, OS, board or private configuration headers. */
#include "ll_aes.h"
#include "ll_atim.h"
#include "ll_audcodec.h"
#include "ll_audprc.h"
#include "ll_btim.h"
#include "ll_crc.h"
#include "ll_dmac.h"
#include "ll_efuse.h"
#include "ll_ezip.h"
#include "ll_gpadc.h"
#include "ll_gpio.h"
#include "ll_gpio_ex.h"
#include "ll_gptim.h"
#include "ll_hpsys_aon.h"
#include "ll_hpsys_cfg.h"
#include "ll_i2c.h"
#include "ll_i2s.h"
#include "ll_lcdc.h"
#include "ll_lptim.h"
#include "ll_mpi.h"
#include "ll_pdm.h"
#include "ll_pinmux.h"
#include "ll_pmuc.h"
#include "ll_ptc.h"
#include "ll_rcc.h"
#include "ll_rng.h"
#include "ll_rtc.h"
#include "ll_sdmmc.h"
#include "ll_spi.h"
#include "ll_usart.h"
#include "ll_wdt.h"

#include <stddef.h>

_Static_assert(offsetof(USART_TypeDef, TDR) == 0x28, "USART data");
_Static_assert(offsetof(I2C_TypeDef, SR) == 0x0c, "I2C status");
_Static_assert(offsetof(EZIP_TypeDef, GREY_PARA) == 0x60, "EZIP grey parameters");
_Static_assert(offsetof(GPIO1_TypeDef, DIR1) == LL_GPIO_BANK_SIZE, "GPIO bank stride");
_Static_assert((uintptr_t)hwp_usbc == 0x50047000, "USBC base");
_Static_assert(offsetof(USBC_X_Typedef, ep) == 0x100, "USBC endpoint table");
_Static_assert(offsetof(USBC_X_Typedef, dmaintr) == 0x200, "USBC DMA interrupt");
_Static_assert(offsetof(USBC_X_Typedef, dpbrxdisl) == 0x340, "USBC double-buffer disable");
_Static_assert(offsetof(USBC_X_Typedef, usbcfg) == 0x370, "USBC vendor config");
_Static_assert(offsetof(USBC_X_Typedef, dbgcntl1) == 0x3bd, "USBC debug control");

#if defined(SF32LB52X)
#include "ll_extdma.h"
#include "ll_tsen.h"
_Static_assert(offsetof(HPSYS_PINMUX_TypeDef, PAD_PA00) == 0x34, "52 pinmux");
_Static_assert(RTC_CR_LPCKSEL == 1, "52 RTC selector");
_Static_assert(EXTDMA_IRQn == 77 && USART1_IRQn == 59, "52 HCPU interrupt map");
#elif defined(SF32LB57X)
_Static_assert(offsetof(HPSYS_PINMUX_TypeDef, PAD_PA00) == 0x68, "57 pinmux");
_Static_assert(sizeof(*hwp_dmac1) == sizeof(GPDMA_TypeDef), "57 DMA1 is GPDMA");
_Static_assert((uintptr_t)hwp_mailbox1 == 0x50082000, "57 HP mailbox");
_Static_assert((uintptr_t)hwp_mailbox2 == 0x40002000, "57 LP mailbox");
_Static_assert((uintptr_t)hwp_patch == 0x40004000, "57 ROM patch controller");
_Static_assert((uintptr_t)hwp_bt_rfc == 0x40082800, "57 RF calibration");
_Static_assert(offsetof(PTM_TypeDef, CCR1) - offsetof(PTM_TypeDef, CCR0) ==
                   sizeof(PTM_CoreRegTypeDef),
               "57 PTM core stride");
_Static_assert(offsetof(USBC_X_Typedef, mode_48m) == 0x3be, "57 USBC 48 MHz mode");
_Static_assert(offsetof(USBC_X_Typedef, fs_lp_rxdata) == 0x3c8, "57 USBC FS LP RX");
#ifdef LL_RTC_LPCLK_LXT32
#error "57 RTC has no CR.LPCKSEL"
#endif
#else
#error "LL requires a supported SiFli SoC"
#endif

#if defined(SOC_BF0_LCPU)
#if defined(__ARM_FP) || defined(__ARM_PCS_VFP)
#error "The SF32LB57 LCPU has no floating-point unit"
#endif
_Static_assert((uintptr_t)hwp_crc == 0x40085000, "LCPU CRC2");
_Static_assert(HCPU2LCPU_IRQn == 23 && ACPU2LCPU_IRQn == 24, "57 LCPU mailbox interrupts");
_Static_assert(__FPU_PRESENT == 0, "LCPU CMSIS");
#elif defined(SOC_BF0_HCPU)
#if !defined(__ARM_PCS_VFP) || (__ARM_FP & 4) == 0
#error "Expected the hard-float ABI and single-precision instructions"
#endif
_Static_assert((uintptr_t)hwp_crc == 0x50048000, "HCPU CRC1");
_Static_assert(LCPU2HCPU_IRQn == 58, "HCPU mailbox interrupt");
_Static_assert(USBC_IRQn == 92, "HCPU USBC interrupt");
#if defined(SF32LB57X)
_Static_assert(PTM1_CORE0_IRQn == 32 && PWM1_IRQn == 105, "57 HCPU interrupt map");
#endif
_Static_assert(__FPU_PRESENT == 1, "HCPU CMSIS");
#else
#error "LL requires a core"
#endif
