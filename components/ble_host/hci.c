#include "host.h"
#include "components/cmsis/cm33.h"
#include "components/hci/hci.h"
#include "components/log/log.h"
#include "components/runtime/semaphore.h"
#ifdef CONFIG_BT_SMP
#include "port/store.h"
#endif

#include <zephyr/bluetooth/crypto.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/drivers/bluetooth.h>
#include <zephyr/sys/byteorder.h>

enum { IDLE_WAIT_MS = 60000, FRAGMENT_WAIT_MS = 500, TX_WAIT_MS = 100 };

static StaticTask_t rx_tcb;
static StackType_t rx_stack[768];
static sf_sem_t rx_ready;
static bt_hci_recv_t deliver;
static sf_ble_host_config_t host;
static volatile int failure;

#ifndef CONFIG_BT_SMP
int bt_rand(void *buf, size_t len)
{
    return bt_hci_le_rand(buf, len);
}
#endif

static void rx_notify(void *unused)
{
    (void)unused;
    sf_sem_give(&rx_ready);
}

/* Keep the first error and wake the receive task, which reports it. */
static void fail(int err)
{
    taskENTER_CRITICAL();
    if (!failure) {
        failure = err;
    }
    taskEXIT_CRITICAL();
    sf_sem_give(&rx_ready);
}

/* A zero wait_ms waits for the next packet. Once a packet has started, bound the
 * wait for its remaining fragments. */
static bool read_bytes(uint8_t *out, size_t size, uint32_t wait_ms)
{
    TickType_t start = xTaskGetTickCount();
    while (size && !failure) {
        int n = sf_hci_read(out, size);
        if (n < 0 || (size_t)n > size) {
            fail(-EIO);
        } else if (n) {
            out += n;
            size -= n;
        } else {
            TickType_t elapsed = xTaskGetTickCount() - start;
            if (wait_ms && elapsed >= wait_ms) {
                fail(-ETIMEDOUT);
            } else {
                (void)sf_sem_take(&rx_ready, wait_ms ? wait_ms - elapsed : IDLE_WAIT_MS);
            }
        }
    }
    return !failure;
}

static struct net_buf *next_packet(void)
{
    uint8_t type, hdr[BT_HCI_ACL_HDR_SIZE];
    if (!read_bytes(&type, 1, 0)) {
        return NULL;
    }
    if (type != BT_HCI_H4_EVT && type != BT_HCI_H4_ACL) {
        fail(-EPROTO);
        return NULL;
    }
    size_t header = type == BT_HCI_H4_EVT ? BT_HCI_EVT_HDR_SIZE : BT_HCI_ACL_HDR_SIZE;
    if (!read_bytes(hdr, header, FRAGMENT_WAIT_MS)) {
        return NULL;
    }
    struct net_buf *buf;
    size_t length;
    if (type == BT_HCI_H4_EVT) {
        length = hdr[1];
        buf = bt_buf_get_evt(hdr[0], false, K_MSEC(FRAGMENT_WAIT_MS));
    } else {
        length = sys_get_le16(hdr + 2);
        buf = bt_buf_get_rx(BT_BUF_ACL_IN, K_MSEC(FRAGMENT_WAIT_MS));
    }
    if (!buf) {
        fail(-ENOBUFS);
        return NULL;
    }
    if (header + length > net_buf_tailroom(buf)) {
        fail(-EPROTO);
    } else {
        net_buf_add_mem(buf, hdr, header);
        if (read_bytes(net_buf_add(buf, length), length, FRAGMENT_WAIT_MS)) {
            return buf;
        }
    }
    net_buf_unref(buf);
    return NULL;
}

/* A partial H4 frame cannot be resynchronized and a faulted controller keeps no
 * link state. Turn the radio off, report once and leave recovery to a reset. */
static _Noreturn void stop_host(void)
{
    sf_hci_stop();
    sf_log_write("BLE HOST FAIL\n");
    if (host.fatal) {
        host.fatal(failure);
    }
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

/* Zephyr ends the offending thread when a Host assertion fails, for example when
 * a command gets no reply. Locked sections and ISRs cannot hand over, so trap. */
_Noreturn void sf_host_oops(void)
{
    if (__get_IPSR() || __get_BASEPRI() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
        __builtin_trap();
    }
    fail(-EFAULT);
    if (xTaskGetCurrentTaskHandle() == (TaskHandle_t)&rx_tcb) {
        stop_host();
    }
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

static void receive(void *unused)
{
    (void)unused;
    for (;;) {
        struct net_buf *buf = next_packet();
        if (!buf) {
            stop_host();
        }
        bool fault =
            bt_buf_get_type(buf) == BT_BUF_EVT && buf->data[0] == BT_HCI_EVT_HARDWARE_ERROR;
        if (fault || deliver(&sf_host_hci, buf)) {
            fail(fault ? -ENODEV : -EPROTO);
            stop_host();
        }
    }
}

static int open_transport(const struct device *dev, bt_hci_recv_t recv)
{
    (void)dev;
    deliver = recv;
    if (!sf_sem_init(&rx_ready, 0, 1)) {
        return -ENOMEM;
    }
    sf_hci_set_rx_callback(rx_notify, NULL);
    /* The ROM publishes a vendor command completion before accepting HCI. */
    uint8_t ready[7];
    if (!read_bytes(ready, sizeof(ready), FRAGMENT_WAIT_MS) || ready[0] != BT_HCI_H4_EVT ||
        ready[1] != BT_HCI_EVT_CMD_COMPLETE || ready[2] != 4 || !ready[3] ||
        sys_get_le16(ready + 4) != 0xfc11 || ready[6]) {
        return -EIO;
    }

    /* Command completions must wake a blocked work queue independently. */
    return xTaskCreateStatic(receive, "ble-rx", ARRAY_SIZE(rx_stack), NULL, 3, rx_stack, &rx_tcb)
               ? 0
               : -ENOMEM;
}

static int transmit(const struct device *dev, struct net_buf *buf)
{
    (void)dev;
    uint8_t type;
    switch (bt_buf_get_type(buf)) {
    case BT_BUF_CMD:
        type = BT_HCI_H4_CMD;
        break;
    case BT_BUF_ACL_OUT:
        type = BT_HCI_H4_ACL;
        break;
    default:
        return -EINVAL;
    }
    if (!net_buf_headroom(buf)) {
        return -ENOBUFS;
    }
    net_buf_push_u8(buf, type);
    TickType_t start = xTaskGetTickCount();
    /* HCI credits keep the ring from filling unless the controller stops reading. */
    while (!sf_hci_write(buf->data, buf->len)) {
        if (failure || xTaskGetTickCount() - start >= TX_WAIT_MS) {
            fail(-ETIMEDOUT);
            net_buf_pull_u8(buf);
            return -EIO;
        }
        vTaskDelay(1);
    }
    net_buf_unref(buf);
    return 0;
}

static const struct bt_hci_driver_api driver = {.open = open_transport, .send = transmit};
const struct device sf_host_hci = {.fops = &driver};

#ifdef CONFIG_BT_SMP
/* The Host is usable once the stored identity and bonds are loaded. */
static void restore(int err)
{
    host.ready(err ? err : sf_host_store_load());
}
#endif

int sf_ble_host_start(const sf_ble_host_config_t *config)
{
    if (!config || !config->ready) {
        return -EINVAL;
    }
    if (host.ready) {
        return -EALREADY;
    }
    bt_ready_cb_t ready = config->ready;
#ifdef CONFIG_BT_SMP
    if (sf_host_store_open(config->bonds)) {
        return -EINVAL;
    }
    ready = restore;
#endif
    host = *config;
    int err = sf_host_work_start();
    if (!err) {
        err = bt_enable(ready);
    }
    if (err) {
        sf_hci_stop();
    }
    return err;
}
