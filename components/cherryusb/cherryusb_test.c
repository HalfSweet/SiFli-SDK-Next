/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "usbd_core.h"
#include "usbd_cdc_acm.h"

#define TEST_VID         0x38F4U
#define TEST_PID         0x0001U
#define TEST_CDC_IN_EP   0x81U
#define TEST_CDC_OUT_EP  0x02U
#define TEST_CDC_INT_EP  0x83U
#define TEST_CDC_FS_MPS  64U
#define TEST_CONFIG_SIZE (9U + CDC_ACM_DESCRIPTOR_LEN)

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, TEST_VID, TEST_PID, 0x0200, 0x01),
};

static const uint8_t config_descriptor[] = {
    USB_CONFIG_DESCRIPTOR_INIT(TEST_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, 100U),
    CDC_ACM_DESCRIPTOR_INIT(0x00, TEST_CDC_INT_EP, TEST_CDC_OUT_EP, TEST_CDC_IN_EP, TEST_CDC_FS_MPS,
                            0x02),
};

static const char *const string_descriptors[] = {
    (const char[]){0x09, 0x04},
    "SiFli",
    "CherryUSB Test",
    "0001",
};

static const uint8_t *get_device_descriptor(uint8_t speed)
{
    (void)speed;
    return device_descriptor;
}

static const uint8_t *get_config_descriptor(uint8_t speed)
{
    (void)speed;
    return config_descriptor;
}

static const char *get_string_descriptor(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index >= (uint8_t)(sizeof(string_descriptors) / sizeof(string_descriptors[0]))) {
        return NULL;
    }
    return string_descriptors[index];
}

static const struct usb_descriptor test_descriptors = {
    .device_descriptor_callback = get_device_descriptor,
    .config_descriptor_callback = get_config_descriptor,
    .string_descriptor_callback = get_string_descriptor,
};

/* Minimal fake USB device controller for host unit tests. */
static struct {
    bool initialized;
    uint8_t address;
    bool stalled;
    uint8_t last_tx_ep;
    uint8_t last_tx_buf[512];
    uint32_t last_tx_len;
    uint32_t tx_calls;
    uint8_t *rx_buf[16];
    uint32_t rx_len[16];
    uint8_t opened_eps[8];
    uint8_t opened_count;
} fake_dc;

int usb_dc_init(uint8_t busid)
{
    (void)busid;
    memset(&fake_dc, 0, sizeof(fake_dc));
    fake_dc.initialized = true;
    return 0;
}

int usb_dc_deinit(uint8_t busid)
{
    (void)busid;
    fake_dc.initialized = false;
    return 0;
}

int usbd_set_address(uint8_t busid, const uint8_t addr)
{
    (void)busid;
    fake_dc.address = addr;
    return 0;
}

int usbd_set_remote_wakeup(uint8_t busid)
{
    (void)busid;
    return 0;
}

uint8_t usbd_get_port_speed(uint8_t busid)
{
    (void)busid;
    return USB_SPEED_FULL;
}

int usbd_ep_open(uint8_t busid, const struct usb_endpoint_descriptor *ep)
{
    (void)busid;
    if (fake_dc.opened_count < sizeof(fake_dc.opened_eps)) {
        fake_dc.opened_eps[fake_dc.opened_count++] = ep->bEndpointAddress;
    }
    return 0;
}

int usbd_ep_close(uint8_t busid, const uint8_t ep)
{
    (void)busid;
    (void)ep;
    return 0;
}

int usbd_ep_set_stall(uint8_t busid, const uint8_t ep)
{
    (void)busid;
    (void)ep;
    fake_dc.stalled = true;
    return 0;
}

int usbd_ep_clear_stall(uint8_t busid, const uint8_t ep)
{
    (void)busid;
    (void)ep;
    fake_dc.stalled = false;
    return 0;
}

int usbd_ep_is_stalled(uint8_t busid, const uint8_t ep, uint8_t *stalled)
{
    (void)busid;
    (void)ep;
    *stalled = fake_dc.stalled ? 1U : 0U;
    return 0;
}

int usbd_ep_start_write(uint8_t busid, const uint8_t ep, const uint8_t *data, uint32_t data_len)
{
    (void)busid;
    fake_dc.last_tx_ep = ep;
    fake_dc.last_tx_len = data_len;
    fake_dc.tx_calls++;
    if (data && data_len > 0U && data_len <= sizeof(fake_dc.last_tx_buf)) {
        memcpy(fake_dc.last_tx_buf, data, data_len);
    }
    return 0;
}

int usbd_ep_start_read(uint8_t busid, const uint8_t ep, uint8_t *data, uint32_t data_len)
{
    (void)busid;
    uint8_t idx = ep & 0x0FU;
    fake_dc.rx_buf[idx] = data;
    fake_dc.rx_len[idx] = data_len;
    return 0;
}

static bool configured = false;
static uint32_t bulk_out_bytes = 0;
static uint32_t bulk_in_bytes = 0;
static uint8_t bulk_rx_storage[64] __attribute__((aligned(4)));
static struct cdc_line_coding active_coding = {115200U, 0U, 0U, 8U};
static bool dtr_state = false;
static bool rts_state = false;

void usbd_cdc_acm_set_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    active_coding = *line_coding;
}

void usbd_cdc_acm_get_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    *line_coding = active_coding;
}

void usbd_cdc_acm_set_dtr(uint8_t busid, uint8_t intf, bool dtr)
{
    (void)busid;
    (void)intf;
    dtr_state = dtr;
}

void usbd_cdc_acm_set_rts(uint8_t busid, uint8_t intf, bool rts)
{
    (void)busid;
    (void)intf;
    rts_state = rts;
}

static void on_bulk_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    bulk_out_bytes += nbytes;
}

static void on_bulk_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    bulk_in_bytes += nbytes;
}

static void on_usbd_event(uint8_t busid, uint8_t event)
{
    if (event == USBD_EVENT_CONFIGURED) {
        configured = true;
        usbd_ep_start_read(busid, TEST_CDC_OUT_EP, bulk_rx_storage, sizeof(bulk_rx_storage));
    } else if (event == USBD_EVENT_RESET) {
        configured = false;
    }
}

static struct usbd_interface intf_ctrl;
static struct usbd_interface intf_data;
static struct usbd_endpoint ep_out = {.ep_addr = TEST_CDC_OUT_EP, .ep_cb = on_bulk_out};
static struct usbd_endpoint ep_in = {.ep_addr = TEST_CDC_IN_EP, .ep_cb = on_bulk_in};

int main(void)
{
    usbd_desc_register(0, &test_descriptors);
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf_ctrl));
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf_data));
    usbd_add_endpoint(0, &ep_out);
    usbd_add_endpoint(0, &ep_in);
    assert(usbd_initialize(0, 0x50047000U, on_usbd_event) == 0);
    assert(fake_dc.initialized);

    usbd_event_reset_handler(0);
    assert(!configured);

    /* GET_DESCRIPTOR (Device) */
    struct usb_setup_packet setup = {
        .bmRequestType = 0x80U,
        .bRequest = USB_REQUEST_GET_DESCRIPTOR,
        .wValue = (uint16_t)(USB_DESCRIPTOR_TYPE_DEVICE << 8),
        .wIndex = 0U,
        .wLength = 18U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(!fake_dc.stalled);
    assert(fake_dc.last_tx_ep == 0x80U);
    assert(fake_dc.last_tx_len == sizeof(device_descriptor));
    assert(memcmp(fake_dc.last_tx_buf, device_descriptor, sizeof(device_descriptor)) == 0);
    usbd_event_ep_in_complete_handler(0, 0x80U, sizeof(device_descriptor));

    /* SET_ADDRESS */
    setup = (struct usb_setup_packet){
        .bmRequestType = 0x00U,
        .bRequest = USB_REQUEST_SET_ADDRESS,
        .wValue = 7U,
        .wIndex = 0U,
        .wLength = 0U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(fake_dc.address == 7U);
    usbd_event_ep_in_complete_handler(0, 0x80U, 0U);

    /* SET_CONFIGURATION */
    setup = (struct usb_setup_packet){
        .bmRequestType = 0x00U,
        .bRequest = USB_REQUEST_SET_CONFIGURATION,
        .wValue = 1U,
        .wIndex = 0U,
        .wLength = 0U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(configured);
    assert(usb_device_is_configured(0));
    usbd_event_ep_in_complete_handler(0, 0x80U, 0U);

    /* CDC SET_LINE_CODING (1000000 8N1) */
    setup = (struct usb_setup_packet){
        .bmRequestType = 0x21U,
        .bRequest = CDC_REQUEST_SET_LINE_CODING,
        .wValue = 0U,
        .wIndex = 0U,
        .wLength = 7U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(fake_dc.rx_buf[0] != NULL && fake_dc.rx_len[0] == 7U);
    const uint8_t coding_wire[7] = {0x40U, 0x42U, 0x0FU, 0x00U, 0x00U, 0x00U, 0x08U};
    memcpy(fake_dc.rx_buf[0], coding_wire, sizeof(coding_wire));
    usbd_event_ep_out_complete_handler(0, 0x00U, 7U);
    assert(active_coding.dwDTERate == 1000000U);
    assert(active_coding.bDataBits == 8U);
    usbd_event_ep_in_complete_handler(0, 0x80U, 0U);

    /* CDC GET_LINE_CODING */
    setup = (struct usb_setup_packet){
        .bmRequestType = 0xA1U,
        .bRequest = CDC_REQUEST_GET_LINE_CODING,
        .wValue = 0U,
        .wIndex = 0U,
        .wLength = 7U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(fake_dc.last_tx_len == 7U);
    assert(memcmp(fake_dc.last_tx_buf, coding_wire, sizeof(coding_wire)) == 0);
    usbd_event_ep_in_complete_handler(0, 0x80U, 7U);

    /* CDC SET_CONTROL_LINE_STATE (DTR=1, RTS=1) */
    setup = (struct usb_setup_packet){
        .bmRequestType = 0x21U,
        .bRequest = CDC_REQUEST_SET_CONTROL_LINE_STATE,
        .wValue = 0x0003U,
        .wIndex = 0U,
        .wLength = 0U,
    };
    usbd_event_ep0_setup_complete_handler(0, (uint8_t *)&setup);
    assert(dtr_state && rts_state);
    usbd_event_ep_in_complete_handler(0, 0x80U, 0U);

    /* Bulk OUT & IN completions */
    usbd_event_ep_out_complete_handler(0, TEST_CDC_OUT_EP, 12U);
    usbd_event_ep_in_complete_handler(0, TEST_CDC_IN_EP, 32U);
    assert(bulk_out_bytes == 12U);
    assert(bulk_in_bytes == 32U);

    assert(usbd_deinitialize(0) == 0);
    assert(!fake_dc.initialized);
    return 0;
}
