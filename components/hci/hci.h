#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Single host, H4 framing. Publish a complete command or ACL packet atomically.
 * Nonblocking reads return the byte count, zero if empty, or -1 on corruption. */
bool sf_hci_write(const uint8_t *packet, size_t size);
int sf_hci_read(uint8_t *out, size_t capacity);

/* Runs in interrupt context at NVIC priority 5 after the controller publishes
 * data. Notifications can coalesce, so read until the ring is empty. */
typedef void (*sf_hci_rx_cb_t)(void *context);

/* Data that arrived earlier notifies at once. NULL masks the interrupt and
 * leaves the transport to polling. Call from the task that owns the reads. */
void sf_hci_set_rx_callback(sf_hci_rx_cb_t callback, void *context);

/* Halt the controller and its radio, from task context. Writes then return
 * false and reads return -1. Only a device reset starts it again. */
void sf_hci_stop(void);

#ifdef __cplusplus
}
#endif
