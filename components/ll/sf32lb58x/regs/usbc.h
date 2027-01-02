/*
 * SPDX-FileCopyrightText: 2019-2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __USBC_H
#define __USBC_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    __IO uint16_t reserved4;
    __IO uint16_t csr0;
    __IO uint16_t reserved5;
    __IO uint16_t reserved6;
    __IO uint16_t count0;
    __IO uint8_t host_type0;
    __IO uint8_t host_naklimit0;
    __IO uint8_t reserved7;
    __IO uint8_t reserved8;
    __IO uint8_t reserved9;
    __IO uint8_t configdata;
} USBC_EP0_TypeDef;

typedef struct {
    __IO uint16_t txmaxp;
    __IO uint16_t txcsr;
    __IO uint16_t rxmaxp;
    __IO uint16_t rxcsr;
    __IO uint16_t rxcount;
    __IO uint8_t txtype;
    __IO uint8_t txinterval;
    __IO uint8_t rxtype;
    __IO uint8_t rxinterval;
    __IO uint8_t reserved0;
    __IO uint8_t fifosize;
} USBC_EPN_TypeDef;

typedef struct {
    /* Common MUSB registers (0x0000..0x000F) */
    __IO uint8_t faddr;
    __IO uint8_t power;
    __IO uint16_t intrtx;
    __IO uint16_t intrrx;
    __IO uint16_t intrtxe;
    __IO uint16_t intrrxe;
    __IO uint8_t intrusb;
    __IO uint8_t intrusbe;
    __IO uint16_t frame;
    __IO uint8_t index;
    __IO uint8_t testmode;

    /* Indexed endpoint registers (0x0010..0x001F) */
    __IO uint16_t txmaxp;
    __IO uint16_t csr0_txcsr;
    __IO uint16_t rxmaxp;
    __IO uint16_t rxcsr;
    __IO uint16_t rxcount;
    __IO uint8_t txtype;
    __IO uint8_t txinterval;
    __IO uint8_t rxtype;
    __IO uint8_t rxinterval;
    __IO uint8_t reserved0;
    __IO uint8_t cfdt_fifosz;

    /* Endpoint FIFOs (0x0020..0x005F) */
    __IO uint32_t fifox[16];

    /* OTG, dynamic FIFO, version & vendor registers (0x0060..0x007F) */
    __IO uint8_t devctl;
    __IO uint8_t reserved1;
    __IO uint8_t txfifosz;
    __IO uint8_t rxfifosz;
    __IO uint16_t txfifoadd;
    __IO uint16_t rxfifoadd;
    __IO uint32_t vcontrol;
    __IO uint16_t hwvers;
    __IO uint16_t reserved2a;
    __IO uint8_t ulpi_busctl;
    __IO uint8_t reserved2b;
    __IO uint16_t reserved2[3];
    __IO uint8_t epinfo;
    __IO uint8_t raminfo;
    __IO uint8_t linkinfo;
    __IO uint8_t vplen;
    __IO uint8_t hseof1;
    __IO uint8_t fseof1;
    __IO uint8_t lseof1;
    __IO uint8_t soft_rst;

    /* Target address registers (0x0080..0x00FF) */
    struct {
        __IO uint8_t txfuncaddr;
        __IO uint8_t reserved0;
        __IO uint8_t txhubaddr;
        __IO uint8_t txhubport;
        __IO uint8_t rxfuncaddr;
        __IO uint8_t reserved1;
        __IO uint8_t rxhubaddr;
        __IO uint8_t rxhubport;
    } tar[16];

    /* Direct endpoint registers (0x0100..0x01FF) */
    union {
        USBC_EP0_TypeDef ep0;
        USBC_EPN_TypeDef epN;
    } ep[16];

    /* DMA registers (0x0200..0x0303) */
    __IO uint32_t dmaintr;
    struct {
        __IO uint32_t cntl;
        __IO uint32_t addr;
        __IO uint32_t count;
        __IO uint32_t rsvd;
    } dma[16];

    /* Request packet count registers (0x0304..0x033F) */
    __IO uint32_t rqpktcount[15];

    /* Double-packet buffering disable (0x0340..0x0343) */
    __IO uint8_t dpbrxdisl;
    __IO uint8_t dpbrxdish;
    __IO uint8_t dpbtxdisl;
    __IO uint8_t dpbtxdish;

    __IO uint32_t rsvd_2[9];

    /* Debug & SiFli UTMI PHY configuration (0x0368..0x03BB) */
    __IO uint8_t dbgl;
    __IO uint8_t dbgh;
    __IO uint16_t reserved_0;
    __IO uint32_t reserved_1;
    __IO uint8_t usbcfg;
    __IO uint8_t utmicfg[25];
    __IO uint8_t reserved_3[6];
    __IO uint32_t dma_addr1;
    __IO uint16_t dma_cnt1;
    __IO uint16_t reserved_9;
    __IO uint32_t dma_addr2;
    __IO uint16_t dma_cnt2;
    __IO uint16_t reserved_10;
    __IO uint8_t dma_cntl;
    __IO uint8_t reserved_11[3];
    __IO uint32_t lpbk_txd;
    __IO uint32_t lpbk_rxd;
    __IO uint8_t lpbk_cntl;
    __IO uint8_t reserved_13[3];
    __IO uint8_t ate;
    __IO uint8_t rsvd0;
    __IO uint8_t rsvd1;
    __IO uint8_t rsvd2;
    __IO uint8_t rsvd3;
    __IO uint8_t ldo25;
    __IO uint8_t utmicfg25;
    __IO uint8_t reserved_15;
    __IO uint8_t swcntl0;
    __IO uint8_t swcntl1;
    __IO uint8_t swcntl2;
    __IO uint8_t swcntl3;
} USBC_TypeDef;

_Static_assert(offsetof(USBC_TypeDef, intrusb) == 0x000Au, "USBC intrusb offset");
_Static_assert(offsetof(USBC_TypeDef, fifox) == 0x0020u, "USBC fifox offset");
_Static_assert(offsetof(USBC_TypeDef, devctl) == 0x0060u, "USBC devctl offset");
_Static_assert(offsetof(USBC_TypeDef, ep) == 0x0100u, "USBC ep offset");
_Static_assert(offsetof(USBC_TypeDef, dmaintr) == 0x0200u, "USBC dmaintr offset");
_Static_assert(offsetof(USBC_TypeDef, dpbrxdisl) == 0x0340u, "USBC dpbrxdisl offset");
_Static_assert(offsetof(USBC_TypeDef, usbcfg) == 0x0370u, "USBC usbcfg offset");
_Static_assert(offsetof(USBC_TypeDef, ldo25) == 0x03B5u, "USBC ldo25 offset");
_Static_assert(offsetof(USBC_TypeDef, swcntl3) == 0x03BBu, "USBC swcntl3 offset");

/* POWER register bits */
#define USB_POWER_ISOUPDATE (0x80U)
#define USB_POWER_SOFTCONN  (0x40U)
#define USB_POWER_HSENAB    (0x20U)
#define USB_POWER_HSMODE    (0x10U)
#define USB_POWER_RESET     (0x08U)
#define USB_POWER_RESUME    (0x04U)
#define USB_POWER_SUSPENDM  (0x02U)
#define USB_POWER_ENSUSPEND (0x01U)

/* INTRUSB / INTRUSBE bits */
#define USB_INTR_VBUSERROR  (0x80U)
#define USB_INTR_SESSREQ    (0x40U)
#define USB_INTR_DISCONNECT (0x20U)
#define USB_INTR_CONNECT    (0x10U)
#define USB_INTR_SOF        (0x08U)
#define USB_INTR_RESET      (0x04U)
#define USB_INTR_RESUME     (0x02U)
#define USB_INTR_SUSPEND    (0x01U)

/* DEVCTL bits */
#define USB_DEVCTL_BDEVICE  (0x80U)
#define USB_DEVCTL_FSDEV    (0x40U)
#define USB_DEVCTL_LSDEV    (0x20U)
#define USB_DEVCTL_VBUS     (0x18U)
#define USB_DEVCTL_HM       (0x04U)
#define USB_DEVCTL_HR       (0x02U)
#define USB_DEVCTL_SESSION  (0x01U)

/* CSR0 peripheral bits */
#define USB_CSR0_FLUSHFIFO     (0x0100U)
#define USB_CSR0_P_SVDSETUPEND (0x0080U)
#define USB_CSR0_P_SVDRXPKTRDY (0x0040U)
#define USB_CSR0_P_SENDSTALL   (0x0020U)
#define USB_CSR0_P_SETUPEND    (0x0010U)
#define USB_CSR0_P_DATAEND     (0x0008U)
#define USB_CSR0_P_SENTSTALL   (0x0004U)
#define USB_CSR0_TXPKTRDY      (0x0002U)
#define USB_CSR0_RXPKTRDY      (0x0001U)

/* TXCSR peripheral bits */
#define USB_TXCSR_AUTOSET      (0x8000U)
#define USB_TXCSR_P_ISO        (0x4000U)
#define USB_TXCSR_MODE         (0x2000U)
#define USB_TXCSR_DMAENAB      (0x1000U)
#define USB_TXCSR_FRCDATATOG   (0x0800U)
#define USB_TXCSR_DMAMODE      (0x0400U)
#define USB_TXCSR_P_INCOMPTX   (0x0080U)
#define USB_TXCSR_CLRDATATOG   (0x0040U)
#define USB_TXCSR_P_SENTSTALL  (0x0020U)
#define USB_TXCSR_P_SENDSTALL  (0x0010U)
#define USB_TXCSR_FLUSHFIFO    (0x0008U)
#define USB_TXCSR_P_UNDERRUN   (0x0004U)
#define USB_TXCSR_FIFONOTEMPTY (0x0002U)
#define USB_TXCSR_TXPKTRDY     (0x0001U)

/* RXCSR peripheral bits */
#define USB_RXCSR_AUTOCLEAR    (0x8000U)
#define USB_RXCSR_P_ISO        (0x4000U)
#define USB_RXCSR_DMAENAB      (0x2000U)
#define USB_RXCSR_DISNYET      (0x1000U)
#define USB_RXCSR_DMAMODE      (0x0800U)
#define USB_RXCSR_INCOMPRX     (0x0100U)
#define USB_RXCSR_CLRDATATOG   (0x0080U)
#define USB_RXCSR_P_SENTSTALL  (0x0040U)
#define USB_RXCSR_P_SENDSTALL  (0x0020U)
#define USB_RXCSR_FLUSHFIFO    (0x0010U)
#define USB_RXCSR_DATAERROR    (0x0008U)
#define USB_RXCSR_P_OVERRUN    (0x0004U)
#define USB_RXCSR_FIFOFULL     (0x0002U)
#define USB_RXCSR_RXPKTRDY     (0x0001U)

/* SiFli USBCFG vendor bits */
#define USB_USBCFG_PLL_EN      (0x40U)
#define USB_USBCFG_AVALID      (0x08U)
#define USB_USBCFG_AVALID_DR   (0x04U)

#endif /* __USBC_H */
