#pragma once

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#ifdef CONFIG_BT_SMP
#include "components/nvs/nvs.h"
#endif

/* Called once with a negative Zephyr errno after an unrecoverable fault. The
 * radio is off by then. Host calls fail or do not return, connections report no
 * disconnection, and only a device reset starts Bluetooth again. Runs in a Host
 * task, so save state and reset without calling the Host. */
typedef void (*sf_ble_host_fatal_cb_t)(int err);

typedef struct {
    /* Required. Runs on the Host work queue. A negative Zephyr errno means that Host
     * initialization failed. That alone neither stops the controller nor calls fatal,
     * and only a device reset allows another start. */
    bt_ready_cb_t ready;
    sf_ble_host_fatal_cb_t fatal; /* Optional. */
#ifdef CONFIG_BT_SMP
    sf_nvs_handle_t bonds; /* Required. Borrowed until a reset. */
#endif
} sf_ble_host_config_t;

/* Start the peripheral Host once the board has released the controller. Copies
 * config. Call once. GATT and connection callbacks run on the Host work queue. */
int sf_ble_host_start(const sf_ble_host_config_t *config);
