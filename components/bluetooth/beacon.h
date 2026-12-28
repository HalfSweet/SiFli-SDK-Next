#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    uint16_t interval; /* 625 us units */
    uint16_t scan_ms;
} sf_ble_config_t;

typedef struct {
    uint16_t last_opcode;
    uint8_t status;
    uint8_t hci_version;
    uint16_t revision;
    uint16_t manufacturer;
    uint32_t commands;
    uint32_t reports;
} sf_ble_info_t;

/* Single owner. Wait for a SiFli controller, scan briefly and advertise a
 * nonconnectable name. The H4 transport and time service are link dependencies. */
bool sf_ble_beacon_start(sf_ble_info_t *info, const sf_ble_config_t *config);
bool sf_ble_beacon_check(sf_ble_info_t *info);

#ifdef __cplusplus
}
#endif
