/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __USBC_X_H
#define __USBC_X_H

/* Mentor USB (MUSB) endpoint 0 registers. */
struct usbc_ep0_regs {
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
};

/* Mentor USB (MUSB) endpoints 1-15 registers. */
struct usbc_epn_regs {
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
};

typedef struct {
    /* Common registers */
    __IO uint8_t faddr;     /* 0x0000 */
    __IO uint8_t power;     /* 0x0001 */
    __IO uint16_t intrtx;   /* 0x0002 */
    __IO uint16_t intrrx;   /* 0x0004 */
    __IO uint16_t intrtxe;  /* 0x0006 */
    __IO uint16_t intrrxe;  /* 0x0008 */
    __IO uint8_t intrusb;   /* 0x000a */
    __IO uint8_t intrusbe;  /* 0x000b */
    __IO uint16_t frame;    /* 0x000c */
    __IO uint8_t index;     /* 0x000e */
    __IO uint8_t testmode;  /* 0x000f */
    /* Indexed registers */
    __IO uint16_t txmaxp;      /* 0x0010 */
    __IO uint16_t csr0_txcsr;  /* 0x0012 */
    __IO uint16_t rxmaxp;      /* 0x0014 */
    __IO uint16_t rxcsr;       /* 0x0016 */
    __IO uint16_t rxcount;     /* 0x0018 */
    __IO uint8_t txtype;       /* 0x001a */
    __IO uint8_t txinterval;   /* 0x001b */
    __IO uint8_t rxtype;       /* 0x001c */
    __IO uint8_t rxinterval;   /* 0x001d */
    __IO uint8_t reserved0;    /* 0x001e */
    __IO uint8_t cfdt_fifosz;  /* 0x001f */
    /* FIFOs */
    __IO uint32_t fifox[0x10]; /* 0x0020 */
    /* OTG, dynamic FIFO, version & vendor registers */
    __IO uint8_t devctl;        /* 0x0060 */
    __IO uint8_t reserved1;     /* 0x0061 */
    __IO uint8_t txfifosz;      /* 0x0062 */
    __IO uint8_t rxfifosz;      /* 0x0063 */
    __IO uint16_t txfifoadd;    /* 0x0064 */
    __IO uint16_t rxfifoadd;    /* 0x0066 */
    __IO uint32_t vcontrol;     /* 0x0068 */
    __IO uint16_t hwvers;       /* 0x006c */
    __IO uint16_t reserved2a;   /* 0x006e */
    __IO uint8_t ulpi_busctl;   /* 0x0070 */
    __IO uint8_t reserved2b;    /* 0x0071 */
    __IO uint16_t reserved2[3]; /* 0x0072 */
    __IO uint8_t epinfo;        /* 0x0078 */
    __IO uint8_t raminfo;       /* 0x0079 */
    __IO uint8_t linkinfo;      /* 0x007a */
    __IO uint8_t vplen;         /* 0x007b */
    __IO uint8_t hseof1;        /* 0x007c */
    __IO uint8_t fseof1;        /* 0x007d */
    __IO uint8_t lseof1;        /* 0x007e */
    __IO uint8_t soft_rst;      /* 0x007f */
    /* Target address registers (0x0080) */
    struct usbc_tar_regs {
        __IO uint8_t txfuncaddr;
        __IO uint8_t reserved0;
        __IO uint8_t txhubaddr;
        __IO uint8_t txhubport;
        __IO uint8_t rxfuncaddr;
        __IO uint8_t reserved1;
        __IO uint8_t rxhubaddr;
        __IO uint8_t rxhubport;
    } tar[0x10];
    /* Endpoint registers (0x0100): ep0 when index == 0, else epN. */
    union usbc_ep_regs {
        struct usbc_ep0_regs ep0;
        struct usbc_epn_regs epN;
    } ep[0x10];

    __IO uint32_t dmaintr; /* 0x0200 */

    struct usbc_dma_regs {
        __IO uint32_t cntl;  /* 0x0204 */
        __IO uint32_t addr;  /* 0x0208 */
        __IO uint32_t count; /* 0x020c */
        __IO uint32_t rsvd;  /* 0x0210 */
    } dma[0x10];

    struct usbc_rqpktcount {
        __IO uint32_t count; /* 0x0304 */
    } rqpktcount[0x0f];

    __IO uint8_t dpbrxdisl; /* 0x0340 */
    __IO uint8_t dpbrxdish; /* 0x0341 */
    __IO uint8_t dpbtxdisl; /* 0x0342 */
    __IO uint8_t dpbtxdish; /* 0x0343 */

    __IO uint32_t rsvd_2[0x09]; /* 0x0344..0x0367 */

    __IO uint8_t dbgl;        /* 0x0368 */
    __IO uint8_t dbgh;        /* 0x0369 */
    __IO uint16_t reserved_0; /* 0x036a */
    __IO uint32_t reserved_1; /* 0x036c */
    __IO uint8_t usbcfg;      /* 0x0370 */

    __IO uint8_t rsvd_3[0x4b]; /* 0x0371..0x03bb */

    __IO uint8_t dbgcntl0;      /* 0x03bc */
    __IO uint8_t dbgcntl1;      /* 0x03bd */
    __IO uint8_t mode_48m;      /* 0x03be */
    __IO uint8_t reserved5;     /* 0x03bf */
    __IO uint8_t fs_lp_cfg;     /* 0x03c0 */
    __IO uint8_t reserved6;     /* 0x03c1 */
    __IO uint8_t reserved7;     /* 0x03c2 */
    __IO uint8_t reserved8;     /* 0x03c3 */
    __IO uint32_t fs_lp_txdata; /* 0x03c4 */
    __IO uint32_t fs_lp_rxdata; /* 0x03c8 */
} USBC_X_Typedef;

/* Vendor configuration register (usbcfg, offset 0x0370) */
#define USB_USBCFG_AVALID_DR (1U << 2)
#define USB_USBCFG_AVALID    (1U << 3)

/* 48 MHz clock mode register (mode_48m, offset 0x03be) */
#define USB_MODE_48M_EN     (1U << 0)
#define USB_MODE_48M_CLK_EN (1U << 1)

/* POWER register */
#define USB_POWER_ISOUPDATE (1U << 7)
#define USB_POWER_SOFTCONN  (1U << 6)
#define USB_POWER_HSENAB    (1U << 5)
#define USB_POWER_HSMODE    (1U << 4)
#define USB_POWER_RESET     (1U << 3)
#define USB_POWER_RESUME    (1U << 2)
#define USB_POWER_SUSPENDM  (1U << 1)
#define USB_POWER_ENSUSPEND (1U << 0)

/* INTRUSB / INTRUSBE register */
#define USB_INTR_VBUSERROR  (1U << 7)
#define USB_INTR_SESSREQ    (1U << 6)
#define USB_INTR_DISCONNECT (1U << 5)
#define USB_INTR_CONNECT    (1U << 4)
#define USB_INTR_SOF        (1U << 3)
#define USB_INTR_BABBLE     (1U << 2)
#define USB_INTR_RESET      (1U << 2)
#define USB_INTR_RESUME     (1U << 1)
#define USB_INTR_SUSPEND    (1U << 0)

/* CSR0 */
#define USB_CSR0_FLUSHFIFO     (0x0100U)
#define USB_CSR0_TXPKTRDY      (0x0002U)
#define USB_CSR0_RXPKTRDY      (0x0001U)
#define USB_CSR0_P_SVDSETUPEND (0x0080U)
#define USB_CSR0_P_SVDRXPKTRDY (0x0040U)
#define USB_CSR0_P_SENDSTALL   (0x0020U)
#define USB_CSR0_P_SETUPEND    (0x0010U)
#define USB_CSR0_P_DATAEND     (0x0008U)
#define USB_CSR0_P_SENTSTALL   (0x0004U)

/* DEVCTL */
#define USB_DEVCTL_BDEVICE    (0x80U)
#define USB_DEVCTL_FSDEV      (0x40U)
#define USB_DEVCTL_LSDEV      (0x20U)
#define USB_DEVCTL_VBUS       (0x18U)
#define USB_DEVCTL_VBUS_SHIFT (3U)
#define USB_DEVCTL_HM         (0x04U)
#define USB_DEVCTL_HR         (0x02U)
#define USB_DEVCTL_SESSION    (0x01U)

#endif
