#include "components/ble_controller/host/boot.h"
#include "components/ble_host/host.h"
#include "components/cmsis/cm33.h"
#include "components/log/log.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>

extern const char gap_name[];
extern const uint16_t adv_interval;

/* Nordic UART Service UUIDs. The current connection may also read the last echo. */
#define UART_UUID(id) BT_UUID_128_ENCODE(id, 0xb5a3, 0xf393, 0xe0a9, 0xe50e24dcca9e)
#define UART_SERVICE  UART_UUID(0x6e400001)
#define UART_RX       UART_UUID(0x6e400002)
#define UART_TX       UART_UUID(0x6e400003)
/* The bonds preset admits only paired peers. */
#ifdef CONFIG_BT_SMP
#define UART_READ  BT_GATT_PERM_READ_ENCRYPT
#define UART_WRITE BT_GATT_PERM_WRITE_ENCRYPT
#else
#define UART_READ  BT_GATT_PERM_READ
#define UART_WRITE BT_GATT_PERM_WRITE
#endif
static uint8_t last_value[CONFIG_BT_L2CAP_TX_MTU - 3];
static uint16_t last_length;

static ssize_t read_tx(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                       uint16_t len, uint16_t offset)
{
    return bt_gatt_attr_read(conn, attr, buf, len, offset, last_value, last_length);
}

static ssize_t write_rx(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags);

static void subscription(const struct bt_gatt_attr *attr, uint16_t value)
{
    (void)attr;
    sf_log_write(value == BT_GATT_CCC_NOTIFY ? "GATT NOTIFY ON\n" : "GATT NOTIFY OFF\n");
}

BT_GATT_SERVICE_DEFINE(uart_service, BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(UART_SERVICE)),
                       BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(UART_RX),
                                              BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
                                              UART_WRITE, NULL, write_rx, NULL),
                       BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(UART_TX),
                                              BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY, UART_READ,
                                              read_tx, NULL, NULL),
                       BT_GATT_CCC(subscription, UART_READ | UART_WRITE));

static ssize_t write_rx(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags)
{
    (void)attr;
    if (flags & BT_GATT_WRITE_FLAG_PREPARE) {
        return BT_GATT_ERR(BT_ATT_ERR_NOT_SUPPORTED);
    }
    if (offset) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    }
    if (len > sizeof(last_value) || len > bt_gatt_get_mtu(conn) - 3) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    }
    const struct bt_gatt_attr *tx = &uart_service.attrs[4];
    if (bt_gatt_is_subscribed(conn, tx, BT_GATT_CCC_NOTIFY)) {
        int err = bt_gatt_notify(conn, tx, buf, len);
        if (err) {
            sf_ble_log_word("GATT NOTIFY FAIL ", -err);
            return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
        }
    }
    memcpy(last_value, buf, len);
    last_length = len;
    sf_ble_log_word("GATT RX bytes=", len);
    return len;
}

static void advertise(void)
{
    const struct bt_data ad[] = {
        BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
        BT_DATA_BYTES(BT_DATA_UUID128_ALL, UART_SERVICE),
    };
    const struct bt_data sd[] = {
        BT_DATA(BT_DATA_NAME_COMPLETE, gap_name, strlen(gap_name)),
    };
    int err = bt_le_adv_start(BT_LE_ADV_PARAM(BT_LE_ADV_OPT_CONN, adv_interval, adv_interval, NULL),
                              ad, ARRAY_SIZE(ad), sd, ARRAY_SIZE(sd));
    if (err) {
        sf_ble_log_word("GATT ADV FAIL ", -err);
        return;
    }
    sf_log_write("GATT ADV ON ");
    sf_log_write(gap_name);
    sf_log_write("\n");
}

static void connected(struct bt_conn *conn, uint8_t err)
{
    (void)conn;
    if (err) {
        sf_ble_log_word("GATT CONNECT ERROR ", err);
        return;
    }
    sf_log_write("GATT CONNECTED\n");
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
    (void)conn;
    memset(last_value, 0, sizeof(last_value));
    last_length = 0;
    sf_ble_log_word("GATT DISCONNECTED reason=", reason);
}

BT_CONN_CB_DEFINE(callbacks) = {
    .connected = connected,
    .disconnected = disconnected,
    .recycled = advertise,
};

#ifdef CONFIG_BT_SMP
static void paired(struct bt_conn *conn, bool bonded)
{
    (void)conn;
    sf_log_write(bonded ? "GATT BONDED\n" : "GATT PAIRED\n");
}

static void pairing_failed(struct bt_conn *conn, enum bt_security_err reason)
{
    (void)conn;
    sf_ble_log_word("GATT PAIRING ERROR ", reason);
}
#endif

static void ready(int err)
{
    if (!err) {
        err = bt_set_name(gap_name);
    }
#ifdef CONFIG_BT_SMP
    /* Without a display or keys the peers pair by Just Works. */
    static struct bt_conn_auth_info_cb pairing = {
        .pairing_complete = paired,
        .pairing_failed = pairing_failed,
    };
    if (!err) {
        err = bt_conn_auth_info_cb_register(&pairing);
    }
#endif
    if (err) {
        sf_ble_log_word("BLE HOST FAIL ", -err);
        return;
    }
    sf_log_write("FREERTOS BLE HOST READY\n");
    advertise();
}

/* Bluetooth restarts only from a device reset. */
static void fatal(int err)
{
    sf_ble_log_word("BLE HOST ERROR ", -err);
    NVIC_SystemReset();
}

int sf_app_main(void)
{
    sf_ble_host_config_t config = {.ready = ready, .fatal = fatal};
#ifdef CONFIG_BT_SMP
    if (sf_nvs_open("nvs", &config.bonds) != SF_OK) {
        sf_log_write("BOND STORE FAIL\n");
        return 5;
    }
#endif
    if (!sf_ble_controller_boot()) {
        return 6;
    }
    int err = sf_ble_host_start(&config);
    if (err) {
        sf_ble_log_word("BLE START FAIL ", -err);
        return 7;
    }
    for (;;) {
        sf_sleep_ms(60000);
    }
}
