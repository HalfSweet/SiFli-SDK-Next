#include "components/ble_controller/host/boot.h"
#include "components/bluetooth/beacon.h"
#include "components/pulse/pulse.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include "components/runtime/api.h"

extern const sf_ble_config_t beacon_config;
extern const sf_pulse_t app_pulses[];
extern const uint32_t app_pulse_count;

static int hci_error(const sf_ble_info_t *info)
{
    sf_ble_log_word("HCI FAIL opcode=", info->last_opcode);
    sf_ble_log_word("status=", info->status);
    return 7;
}

int sf_app_main(void)
{
    if (!app_pulse_count) {
        return 1;
    }
    if (!sf_ble_controller_boot()) {
        return 6;
    }
    sf_ble_info_t info = {0};
    if (!sf_ble_beacon_start(&info, &beacon_config)) {
        return hci_error(&info);
    }
    sf_ble_log_word("HCI version=", info.hci_version);
    sf_ble_log_word("HCI revision=", info.revision);
    sf_ble_log_word("HCI manufacturer=", info.manufacturer);
    sf_ble_log_word("LE scan reports=", info.reports);
    sf_log_write("LE ADV ON ");
    sf_log_write(beacon_config.name);
    sf_log_write("\n");
    for (uint32_t i = 0; i < app_pulse_count; ++i) {
        if (!sf_output_open(app_pulses[i].pin)) {
            return 1;
        }
    }
    for (;;) {
        for (uint32_t i = 0; i < app_pulse_count; ++i) {
            if (!sf_pulse_emit(&app_pulses[i])) {
                return 1;
            }
        }
        if (!sf_ble_beacon_check(&info)) {
            return hci_error(&info);
        }
        sf_ble_log_word("IPC HCI commands=", info.commands);
        sf_log_write("SF32LB57-LCD CYCLE OK\n");
    }
}
