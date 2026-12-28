#include "components/ble_controller/host/boot.h"
#include "components/log/log.h"
#include "components/ble_controller/controller.h"

_Alignas(4) static const uint8_t controller_image[] = {
#include "controller_bytes.inc"
};

void sf_ble_log_word(const char *label, uint32_t value)
{
    char text[] = "00000000\n";
    for (int i = 7; i >= 0; --i) {
        text[i] = "0123456789abcdef"[value & 15];
        value >>= 4;
    }
    sf_log_write(label);
    sf_log_write(text);
}

bool sf_ble_controller_boot(void)
{
    sf57_controller_boot_t boot;
    sf_log_write("HCPU controller boot\n");
    const char *error = sf57_controller_start(controller_image, sizeof(controller_image), &boot);
    if (error) {
        sf_log_write("LCPU FAIL ");
        sf_log_write(error);
        sf_log_write("\n");
        return false;
    }
    sf_ble_log_word("HCPU CPUID=", boot.host_id);
    sf_ble_log_word("LCPU CPUID=", boot.controller_id);
    sf_ble_log_word("LCPU VTOR=", boot.vtor);
    sf_ble_log_word("IPC challenge=", boot.challenge);
    sf_ble_log_word("IPC response=", boot.response);
    sf_log_write("LCPU ROM PATCH + RF + IPC OK\n");
    return true;
}
