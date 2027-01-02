/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <stdint.h>

#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "ll_hpsys_cfg.h"
#include "ll_rcc.h"
#include "register.h"

#include "usbd_core.h"
#include "usb_musb_reg.h"

#ifndef CONFIG_USB_MUSB_SIFLI
#error "SiFli MUSB port requires CONFIG_USB_MUSB_SIFLI in usb_config.h"
#endif

#define SF_USB_PAD_ANALOG_FSEL 0x0FU
#define SF_USB_IRQ_PRIORITY    5U

static volatile bool musb_irq_ready;

static void sf_usb_busy_wait_us(uint32_t us)
{
    uint32_t hz = sf_clock_get_hz(SF_CLOCK_HCLK);
    if (hz == 0U) {
        hz = SF_CLOCK_HCLK_MAX_HZ;
    }
    /* Each loop iteration takes at least 3 cycles on Cortex-M33. */
    uint32_t iters = (uint32_t)(((uint64_t)hz * us) / 3000000ULL) + 1U;
    for (volatile uint32_t i = 0; i < iters; i++) {
        __NOP();
    }
}

static void sf_usb_configure_pads(void)
{
    const uint32_t clear_mask = HPSYS_PINMUX_PAD_PA00_FSEL_Msk | HPSYS_PINMUX_PAD_PA00_PE_Msk |
                                HPSYS_PINMUX_PAD_PA00_IE_Msk;

    sf_clock_enable(SF_GATE_PINMUX1);

    MODIFY_REG(hwp_pinmux1->PAD_PA35, clear_mask, SF_USB_PAD_ANALOG_FSEL);
    MODIFY_REG(hwp_pinmux1->PAD_PA36, clear_mask, SF_USB_PAD_ANALOG_FSEL);

#ifdef SF32LB52X
    /* Clear RTC wake pull bits on PA35 (USB_DP) and PA36 (USB_DM). */
    const uint32_t wake_mask = (1U << (35U - 28U)) | (1U << (36U - 28U));
    CLEAR_BIT(hwp_rtc->PAWK1R, wake_mask);
    CLEAR_BIT(hwp_rtc->PAWK2R, wake_mask);
#endif
}

uint8_t usbd_get_musb_fifo_cfg(struct musb_fifo_cfg **cfg)
{
    *cfg = NULL;
    return 0;
}

void usbd_musb_delay_ms(uint8_t ms)
{
    sf_usb_busy_wait_us((uint32_t)ms * 1000U);
}

void usb_dc_low_level_init(uint8_t busid)
{
    (void)busid;

    sf_usb_configure_pads();

#ifdef SF32LB57X
    ll_cfg_anau_bandgap_enable(hwp_hpsys_cfg);
#endif

    sf_clock_enable(SF_GATE_USBC);
    sf_clock_reset(SF_GATE_USBC);

#ifdef SF32LB57X
    /* Allow the analog bandgap and USBC clock gate to settle before selecting 48 MHz mode. */
    sf_usb_busy_wait_us(10U);
    hwp_usbc->mode_48m = USB_MODE_48M_EN | USB_MODE_48M_CLK_EN;
#elif defined(SF32LB52X)
    uint32_t sys_hz = sf_clock_get_hz(SF_CLOCK_SYS);
    if (sys_hz >= 60000000U && (sys_hz % 60000000U) == 0U && (sys_hz / 60000000U) <= 7U) {
        ll_rcc_set_usb_clock_source(hwp_hpsys_rcc, LL_RCC_USB_CLKSRC_HPSYS);
        ll_rcc_set_usb_div(hwp_hpsys_rcc, sys_hz / 60000000U);
    } else {
        uint32_t dll2_hz = sf_clock_get_hz(SF_CLOCK_DLL2);
        if (dll2_hz >= 60000000U && (dll2_hz % 60000000U) == 0U && (dll2_hz / 60000000U) <= 7U) {
            ll_rcc_set_usb_clock_source(hwp_hpsys_rcc, LL_RCC_USB_CLKSRC_DLL2);
            ll_rcc_set_usb_div(hwp_hpsys_rcc, dll2_hz / 60000000U);
        }
    }
#endif

    SET_BIT(hwp_hpsys_cfg->USBCR,
            HPSYS_CFG_USBCR_DM_PD | HPSYS_CFG_USBCR_DP_EN | HPSYS_CFG_USBCR_USB_EN);

    hwp_usbc->usbcfg |= (USB_USBCFG_AVALID | USB_USBCFG_AVALID_DR);
    hwp_usbc->dpbrxdisl = 0xFEU;
    hwp_usbc->dpbtxdisl = 0xFEU;

    NVIC_SetPriority(USBC_IRQn, SF_USB_IRQ_PRIORITY);
    NVIC_ClearPendingIRQ(USBC_IRQn);
    musb_irq_ready = true;
    NVIC_EnableIRQ(USBC_IRQn);
}

void usb_dc_low_level_deinit(uint8_t busid)
{
    (void)busid;

    NVIC_DisableIRQ(USBC_IRQn);
    musb_irq_ready = false;
    NVIC_ClearPendingIRQ(USBC_IRQn);

    CLEAR_BIT(hwp_hpsys_cfg->USBCR,
              HPSYS_CFG_USBCR_DM_PD | HPSYS_CFG_USBCR_DP_EN | HPSYS_CFG_USBCR_USB_EN);

    sf_clock_reset(SF_GATE_USBC);
    sf_usb_busy_wait_us(100U);
    sf_clock_disable(SF_GATE_USBC);
}

void usb_dc_musb_pend_irq(uint8_t busid)
{
    (void)busid;
    if (musb_irq_ready) {
        NVIC_SetPendingIRQ(USBC_IRQn);
    }
}

void USBC_IRQHandler(void)
{
    if (!musb_irq_ready) {
        NVIC_DisableIRQ(USBC_IRQn);
        NVIC_ClearPendingIRQ(USBC_IRQn);
        return;
    }
    USBD_IRQHandler(0);
}
