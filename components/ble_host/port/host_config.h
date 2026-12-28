#pragma once

/* Fixed peripheral profile for one LE connection. Provision ATT for an MTU
 * of 247 and reserve room for the 4-byte L2CAP header in each ACL buffer. */
#define CONFIG_BT                           1
#define CONFIG_BT_HCI                       1
#define CONFIG_BT_HCI_HOST                  1
#define CONFIG_BT_PERIPHERAL                1
#define CONFIG_BT_BROADCASTER               1
#define CONFIG_BT_CONN                      1
#define CONFIG_BT_CONN_TX                   1
#define CONFIG_BT_MAX_CONN                  1
#define CONFIG_BT_CONN_TX_MAX               6
#define CONFIG_BT_CONN_TX_USER_DATA_SIZE    16
#define CONFIG_BT_CONN_FRAG_COUNT           2
#define CONFIG_BT_CONN_PARAM_UPDATE_TIMEOUT 5000
#define CONFIG_BT_ID_MAX                    1

#define CONFIG_BT_DEVICE_NAME         "SiFli"
#define CONFIG_BT_DEVICE_NAME_DYNAMIC 1
#define CONFIG_BT_DEVICE_NAME_MAX     26
#define CONFIG_BT_DEVICE_APPEARANCE   0
#define CONFIG_BT_RECV_WORKQ_SYS      1

#define CONFIG_BT_HCI_CMD_COUNT             4
#define CONFIG_BT_BUF_CMD_TX_SIZE           65
#define CONFIG_BT_BUF_CMD_TX_COUNT          4
#define CONFIG_BT_BUF_EVT_RX_SIZE           255
#define CONFIG_BT_BUF_EVT_RX_COUNT          12
#define CONFIG_BT_BUF_EVT_DISCARDABLE_COUNT 2
#define CONFIG_BT_BUF_EVT_DISCARDABLE_SIZE  43
#define CONFIG_BT_L2CAP_TX_MTU              247
#define CONFIG_BT_BUF_ACL_RX_SIZE           (CONFIG_BT_L2CAP_TX_MTU + 4)
#define CONFIG_BT_BUF_ACL_RX_COUNT          8
#define CONFIG_BT_BUF_ACL_TX_SIZE           CONFIG_BT_BUF_ACL_RX_SIZE
#define CONFIG_BT_BUF_ACL_TX_COUNT          6
#define CONFIG_BT_L2CAP_TX_BUF_COUNT        6
#define CONFIG_BT_ATT_TX_COUNT              6
#define CONFIG_BT_ATT_PREPARE_COUNT         0
#define CONFIG_BT_HCI_RESERVE               1
#define CONFIG_BT_ASSERT                    1
#define CONFIG_BT_LIM_ADV_TIMEOUT           30

/* The bonds option of component.yaml sets the number of paired devices. */
#ifndef CONFIG_BT_MAX_PAIRED
#define CONFIG_BT_MAX_PAIRED 0
#endif

#if CONFIG_BT_MAX_PAIRED
/* LE Secure Connections only, with the controller's P-256 and bonds kept by
 * store.c. The stored database hash tells bonded clients when a firmware update
 * changes the services. */
#define CONFIG_BT_SMP                         1
#define CONFIG_BT_SMP_SC_PAIR_ONLY            1
#define CONFIG_BT_SMP_ENFORCE_MITM            1
#define CONFIG_BT_SMP_MIN_ENC_KEY_SIZE        16
#define CONFIG_BT_ECC                         1
#define CONFIG_BT_BONDABLE                    1
#define CONFIG_BT_GATT_AUTO_SEC_REQ           1
#define CONFIG_BT_GATT_SERVICE_CHANGED        1
#define CONFIG_BT_GATT_CACHING                1
#define CONFIG_BT_SETTINGS                    1
#define CONFIG_BT_SETTINGS_CCC_LAZY_LOADING   1
#define CONFIG_BT_SETTINGS_DELAYED_STORE      1
#define CONFIG_BT_SETTINGS_DELAYED_STORE_MS   1000
#define CONFIG_BT_SETTINGS_CCC_STORE_ON_WRITE 1
#define CONFIG_BT_SETTINGS_CF_STORE_ON_WRITE  1
#define CONFIG_BT_SETTINGS_CCC_STORE_MAX      16
#endif
