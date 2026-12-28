#include "beacon.h"
#include "components/hci/hci.h"
#include "components/runtime/time.h"
#include <string.h>
#include <zephyr/bluetooth/hci_types.h>

/* No ACL traffic or connections. Only command-complete and LE reports are
 * expected. Bound both waiting time and the number of unsolicited events. */
typedef struct {
    uint8_t packet, code, length;
    uint8_t params[255];
} event_t;

enum { SIFLI_READY = 0xfc11, WAIT_MS = 500, MAX_EVENTS = 128 };

static bool read_exact(uint8_t *out, size_t len, unsigned *budget)
{
    while (len) {
        int count = sf_hci_read(out, len);
        if (count < 0 || (size_t)count > len) {
            return false;
        }
        if (!count) {
            if (!*budget) {
                return false;
            }
            --*budget;
            sf_sleep_ms(1);
        }
        out += count;
        len -= count;
    }
    return true;
}

static bool event(event_t *evt, unsigned *budget)
{
    return read_exact((uint8_t *)evt, 3, budget) && evt->packet == BT_HCI_H4_EVT &&
           read_exact(evt->params, evt->length, budget);
}

/* Validate legacy advertising report boundaries without logging or retaining
 * addresses, payloads or other identifiers from nearby devices. */
static bool scan_report(sf_ble_info_t *info, const event_t *evt)
{
    if (evt->code != BT_HCI_EVT_LE_META_EVENT || evt->length < 2 ||
        evt->params[0] != BT_HCI_EVT_LE_ADVERTISING_REPORT || !evt->params[1]) {
        return false;
    }
    size_t position = 2;
    for (unsigned i = 0; i < evt->params[1]; ++i) {
        if (position + 10 > evt->length || evt->params[position + 8] > 31) {
            return false;
        }
        position += 10 + evt->params[position + 8];
    }
    if (position != evt->length) {
        return false;
    }
    info->reports += evt->params[1];
    return true;
}

static bool complete(sf_ble_info_t *info, uint16_t opcode, void *reply, uint8_t length)
{
    unsigned budget = WAIT_MS;
    event_t evt;
    for (unsigned i = 0; i < MAX_EVENTS; ++i) {
        if (!event(&evt, &budget)) {
            return false;
        }
        if (scan_report(info, &evt)) {
            continue;
        }
        if (evt.code != BT_HCI_EVT_CMD_COMPLETE || evt.length < 4 || !evt.params[0] ||
            (evt.params[1] | (evt.params[2] << 8)) != opcode) {
            return false;
        }
        info->status = evt.params[3];
        if (info->status || evt.length != 3 + length) {
            return false;
        }
        if (reply) {
            memcpy(reply, &evt.params[3], length);
        }
        return true;
    }
    return false;
}

static bool command(sf_ble_info_t *info, uint16_t opcode, const void *params, uint8_t size,
                    void *reply, uint8_t length)
{
    uint8_t packet[4 + sizeof(struct bt_hci_cp_le_set_adv_data)] = {
        BT_HCI_H4_CMD,
        (uint8_t)opcode,
        (uint8_t)(opcode >> 8),
        size,
    };
    info->last_opcode = opcode;
    info->status = 0xff;
    if (size > sizeof(packet) - 4) {
        return false;
    }
    if (size) {
        memcpy(&packet[4], params, size);
    }
    if (!sf_hci_write(packet, 4u + size) || !complete(info, opcode, reply, length)) {
        return false;
    }
    ++info->commands;
    return true;
}

static bool passive_scan(sf_ble_info_t *info, unsigned scan_ms)
{
    const uint8_t events[] = {0xff, 0xff, 0xfb, 0xff, 0x07, 0xf8, 0xbf, 0x3d};
    const uint8_t le_events[] = {2, 0, 0, 0, 0, 0, 0, 0};
    const struct bt_hci_cp_le_set_scan_param params = {
        .scan_type = BT_HCI_LE_SCAN_PASSIVE,
        .interval = 32,
        .window = 32,
        .addr_type = BT_HCI_OWN_ADDR_RANDOM,
    };
    struct bt_hci_cp_le_set_scan_enable scan = {
        .enable = BT_HCI_LE_SCAN_ENABLE,
        .filter_dup = BT_HCI_LE_SCAN_FILTER_DUP_ENABLE,
    };
    if (!command(info, BT_HCI_OP_SET_EVENT_MASK, events, sizeof(events), NULL, 1) ||
        !command(info, BT_HCI_OP_LE_SET_EVENT_MASK, le_events, sizeof(le_events), NULL, 1) ||
        !command(info, BT_HCI_OP_LE_SET_SCAN_PARAM, &params, sizeof(params), NULL, 1) ||
        !command(info, BT_HCI_OP_LE_SET_SCAN_ENABLE, &scan, sizeof(scan), NULL, 1)) {
        return false;
    }
    /* Drain reports throughout the scan to keep the 492-byte queue moving. */
    bool ok = true;
    for (unsigned i = 0; i < scan_ms && ok; ++i) {
        for (unsigned j = 0; j < 16; ++j) {
            event_t evt;
            int count = sf_hci_read(&evt.packet, 1);
            if (count == 0) {
                break;
            }
            unsigned budget = 10;
            if (count != 1 || evt.packet != BT_HCI_H4_EVT ||
                !read_exact((uint8_t *)&evt + 1, 2, &budget) ||
                !read_exact(evt.params, evt.length, &budget) || !scan_report(info, &evt)) {
                ok = false;
                break;
            }
        }
        sf_sleep_ms(1);
    }
    scan.enable = BT_HCI_LE_SCAN_DISABLE;
    return command(info, BT_HCI_OP_LE_SET_SCAN_ENABLE, &scan, sizeof(scan), NULL, 1) && ok;
}

bool sf_ble_beacon_check(sf_ble_info_t *info)
{
    struct bt_hci_rp_read_local_version_info version;
    if (!info ||
        !command(info, BT_HCI_OP_READ_LOCAL_VERSION_INFO, NULL, 0, &version, sizeof(version))) {
        return false;
    }
    info->hci_version = version.hci_version;
    info->revision = version.hci_revision;
    info->manufacturer = version.manufacturer;
    return true;
}

bool sf_ble_beacon_start(sf_ble_info_t *info, const sf_ble_config_t *config)
{
    if (!info || !config || config->interval < 160 || config->interval > 16384 ||
        config->scan_ms > 5000 || !config->name || !config->name[0] || strlen(config->name) > 26) {
        return false;
    }
    *info = (sf_ble_info_t){.last_opcode = SIFLI_READY, .status = 0xff};
    struct bt_hci_rp_le_rand random;
    if (!complete(info, SIFLI_READY, NULL, 1) ||
        !command(info, BT_HCI_OP_RESET, NULL, 0, NULL, 1) || !sf_ble_beacon_check(info) ||
        !command(info, BT_HCI_OP_LE_RAND, NULL, 0, &random, sizeof(random))) {
        return false;
    }
    /* Generate a new static random address at boot, with both 0 and 1 bits. */
    random.rand[5] |= 0xc0;
    random.rand[0] = (random.rand[0] & 0xfc) | 1;
    if (!command(info, BT_HCI_OP_LE_SET_RANDOM_ADDRESS, random.rand, 6, NULL, 1) ||
        (config->scan_ms && !passive_scan(info, config->scan_ms))) {
        return false;
    }
    const struct bt_hci_cp_le_set_adv_param params = {
        .min_interval = config->interval,
        .max_interval = config->interval,
        .type = BT_HCI_ADV_NONCONN_IND,
        .own_addr_type = BT_HCI_OWN_ADDR_RANDOM,
        .channel_map = 7,
    };
    const char *name = config->name;
    const size_t n = strlen(name);
    struct bt_hci_cp_le_set_adv_data adv = {
        .len = (uint8_t)(5 + n),
        .data = {2, 1, 6, (uint8_t)(1 + n), 9},
    };
    memcpy(&adv.data[5], name, n);
    const uint8_t on = BT_HCI_LE_ADV_ENABLE;
    return command(info, BT_HCI_OP_LE_SET_ADV_PARAM, &params, sizeof(params), NULL, 1) &&
           command(info, BT_HCI_OP_LE_SET_ADV_DATA, &adv, sizeof(adv), NULL, 1) &&
           command(info, BT_HCI_OP_LE_SET_ADV_ENABLE, &on, sizeof(on), NULL, 1);
}
