/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* USB CDC-ACM transport, time and reset for the SRAM flash stub. */
#include <string.h>

#include "components/clock/clock.h"
#include "components/clock/gate.h"
#include "components/cmsis/cm33.h"
#include "components/flash_stub/frame.h"
#include "components/flash_stub/port.h"

#include "ll_hpsys_aon.h"
#include "ll_rcc.h"
#include "register.h"

#include "usbd_core.h"
#include "usbd_cdc_acm.h"

#define STUB_USB_VID         0x38F4U
#define STUB_USB_PID         0x0001U
#define STUB_USB_BCD_DEVICE  0x0200U
#define STUB_USB_CDC_IN_EP   0x81U
#define STUB_USB_CDC_OUT_EP  0x02U
#define STUB_USB_CDC_INT_EP  0x83U
#define STUB_USB_CDC_FS_MPS  64U
#define STUB_USB_CONFIG_SIZE (9U + CDC_ACM_DESCRIPTOR_LEN)

enum {
    RX_RING_SIZE = 16 * 1024,
    RX_RING_MASK = RX_RING_SIZE - 1,
    DETACH_SETTLE_MS = 50,
    RESET_TX_TIMEOUT_MS = 200,
    RESET_SETTLE_MS = 10,
    RESET_DETACH_MS = 20,
};

static const uint8_t stub_device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, STUB_USB_VID, STUB_USB_PID,
                               STUB_USB_BCD_DEVICE, 0x01),
};

static const uint8_t stub_config_descriptor[] = {
    USB_CONFIG_DESCRIPTOR_INIT(STUB_USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, 100U),
    CDC_ACM_DESCRIPTOR_INIT(0x00, STUB_USB_CDC_INT_EP, STUB_USB_CDC_OUT_EP, STUB_USB_CDC_IN_EP,
                            STUB_USB_CDC_FS_MPS, 0x02),
};

static const char *const stub_string_descriptors[] = {
    (const char[]){0x09, 0x04},
    "SiFli",
    "SiFli Flash Stub",
    "0001",
};

static const uint8_t *stub_get_device_descriptor(uint8_t speed)
{
    (void)speed;
    return stub_device_descriptor;
}

static const uint8_t *stub_get_config_descriptor(uint8_t speed)
{
    (void)speed;
    return stub_config_descriptor;
}

static const char *stub_get_string_descriptor(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index >= (uint8_t)(sizeof(stub_string_descriptors) / sizeof(stub_string_descriptors[0]))) {
        return NULL;
    }
    return stub_string_descriptors[index];
}

static const struct usb_descriptor stub_usb_descriptors = {
    .device_descriptor_callback = stub_get_device_descriptor,
    .config_descriptor_callback = stub_get_config_descriptor,
    .string_descriptor_callback = stub_get_string_descriptor,
};

static uint8_t rx_ring[RX_RING_SIZE];
static volatile uint32_t rx_head;
static volatile uint32_t rx_tail;
static volatile bool rx_armed;
static volatile bool tx_busy;
static volatile bool usb_configured;

static uint8_t rx_pkt[STUB_USB_CDC_FS_MPS] __attribute__((aligned(4)));
static uint8_t tx_buf[FRAME_WIRE] __attribute__((aligned(4)));

static struct cdc_line_coding active_line_coding = {
    .dwDTERate = 115200U,
    .bCharFormat = 0U,
    .bParityType = 0U,
    .bDataBits = 8U,
};

static void wait_ms(uint32_t ms)
{
    const uint32_t start = port_ms();
    while (port_ms() - start < ms) {
    }
}

void usbd_cdc_acm_set_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    active_line_coding = *line_coding;
}

void usbd_cdc_acm_get_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    *line_coding = active_line_coding;
}

static void on_cdc_bulk_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)ep;
    uint32_t used = rx_head - rx_tail;
    uint32_t free_space = RX_RING_SIZE - used;
    uint32_t take = nbytes < free_space ? nbytes : free_space;
    uint32_t pos = rx_head & RX_RING_MASK;
    uint32_t first = RX_RING_SIZE - pos;
    if (first > take) {
        first = take;
    }
    memcpy(rx_ring + pos, rx_pkt, first);
    if (take > first) {
        memcpy(rx_ring, rx_pkt + first, take - first);
    }
    rx_head += take;

    if (usb_configured && (RX_RING_SIZE - (rx_head - rx_tail)) >= sizeof(rx_pkt)) {
        rx_armed = true;
        if (usbd_ep_start_read(busid, STUB_USB_CDC_OUT_EP, rx_pkt, sizeof(rx_pkt)) != 0) {
            rx_armed = false;
        }
    } else {
        rx_armed = false;
    }
}

static void on_cdc_bulk_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)ep;
    if (nbytes > 0U && (nbytes % STUB_USB_CDC_FS_MPS) == 0U) {
        if (usbd_ep_start_write(busid, STUB_USB_CDC_IN_EP, NULL, 0U) != 0) {
            tx_busy = false;
        }
        return;
    }
    tx_busy = false;
}

static void on_usbd_event(uint8_t busid, uint8_t event)
{
    switch (event) {
    case USBD_EVENT_RESET:
    case USBD_EVENT_DISCONNECTED:
        usb_configured = false;
        tx_busy = false;
        rx_armed = false;
        break;
    case USBD_EVENT_CONFIGURED:
        usb_configured = true;
        tx_busy = false;
        rx_head = 0U;
        rx_tail = 0U;
        rx_armed = true;
        if (usbd_ep_start_read(busid, STUB_USB_CDC_OUT_EP, rx_pkt, sizeof(rx_pkt)) != 0) {
            rx_armed = false;
        }
        break;
    default:
        break;
    }
}

void port_start(void)
{
    /* Detach any USB session inherited from the boot ROM so the host observes a clean
     * re-enumeration when the stub attaches with bcdDevice = 0x0200. */
    NVIC_DisableIRQ(USBC_IRQn);
    NVIC_ClearPendingIRQ(USBC_IRQn);
    CLEAR_BIT(hwp_hpsys_cfg->USBCR,
              HPSYS_CFG_USBCR_DM_PD | HPSYS_CFG_USBCR_DP_EN | HPSYS_CFG_USBCR_USB_EN);
    sf_clock_reset(SF_GATE_USBC);
    sf_clock_disable(SF_GATE_USBC);

    ll_aon_hxt48_req_set(hwp_hpsys_aon, LL_AON_PM_ACTIVE);
    for (uint32_t n = 48000; n && !ll_aon_hxt48_is_ready(hwp_hpsys_aon); --n) {
    }
    if (ll_aon_hxt48_is_ready(hwp_hpsys_aon)) {
        ll_rcc_set_sys_clock_source(hwp_hpsys_rcc, LL_RCC_SYS_CLKSRC_HXT48);
        __DSB();
    }
    (void)sf_clock_set_hclk(240000000);

    wait_ms(DETACH_SETTLE_MS);
}

uint32_t port_ms(void)
{
    static uint32_t last, rest, ms;
    if (!(DCB->DEMCR & DCB_DEMCR_TRCENA_Msk)) {
        DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    }
    const uint32_t now = DWT->CYCCNT, per_ms = sf_clock_get_hz(SF_CLOCK_HCLK) / 1000U;
    rest += now - last;
    last = now;
    ms += rest / per_ms;
    rest %= per_ms;
    return ms;
}

uint32_t port_chip(void)
{
    return hwp_hpsys_cfg->IDR;
}

void port_reset(void)
{
    const uint32_t start = port_ms();
    while (port_sending() && (port_ms() - start < RESET_TX_TIMEOUT_MS)) {
    }
    wait_ms(RESET_SETTLE_MS);
    (void)usbd_deinitialize(0);
    wait_ms(RESET_DETACH_MS);
    NVIC_SystemReset();
    for (;;) {
    }
}

size_t port_receive(const uint8_t **data)
{
    const uint32_t head = rx_head;
    const uint32_t tail = rx_tail;
    const uint32_t avail = head - tail;
    const uint32_t pos = tail & RX_RING_MASK;
    const uint32_t contig = RX_RING_SIZE - pos;
    *data = rx_ring + pos;
    return avail < contig ? avail : contig;
}

void port_consume(size_t size)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    rx_tail += (uint32_t)size;
    if (usb_configured && !rx_armed && (RX_RING_SIZE - (rx_head - rx_tail)) >= sizeof(rx_pkt)) {
        rx_armed = true;
        if (usbd_ep_start_read(0, STUB_USB_CDC_OUT_EP, rx_pkt, sizeof(rx_pkt)) != 0) {
            rx_armed = false;
        }
    }
    __set_PRIMASK(primask);
}

bool port_sending(void)
{
    return tx_busy;
}

void port_send(const uint8_t *data, size_t size)
{
    if (size == 0U || size > sizeof(tx_buf)) {
        return;
    }
    memcpy(tx_buf, data, size);
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (usb_configured) {
        tx_busy = true;
        if (usbd_ep_start_write(0, STUB_USB_CDC_IN_EP, tx_buf, (uint32_t)size) != 0) {
            tx_busy = false;
        }
    }
    __set_PRIMASK(primask);
}

bool port_can_baud(uint32_t rate)
{
    return rate >= 9600U;
}

void port_set_baud(uint32_t rate)
{
    static bool ready;
    static struct usbd_interface intf_ctrl;
    static struct usbd_interface intf_data;
    static struct usbd_endpoint ep_out = {
        .ep_addr = STUB_USB_CDC_OUT_EP,
        .ep_cb = on_cdc_bulk_out,
    };
    static struct usbd_endpoint ep_in = {
        .ep_addr = STUB_USB_CDC_IN_EP,
        .ep_cb = on_cdc_bulk_in,
    };

    (void)rate;
    if (ready) {
        return;
    }
    ready = true;
    usbd_desc_register(0, &stub_usb_descriptors);
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf_ctrl));
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf_data));
    usbd_add_endpoint(0, &ep_out);
    usbd_add_endpoint(0, &ep_in);
    (void)usbd_initialize(0, USBC_BASE, on_usbd_event);
}
