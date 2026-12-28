#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Boot the embedded LCPU extension and log the ROM handoff for sdk.py run. */
bool sf_ble_controller_boot(void);
/* Print the label and eight hexadecimal digits as one console line. */
void sf_ble_log_word(const char *label, uint32_t value);

#ifdef __cplusplus
}
#endif
