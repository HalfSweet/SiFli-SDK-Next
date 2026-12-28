#ifndef SF_I2C_MASTER_H
#define SF_I2C_MASTER_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Each controller has a unique address and independent static bus storage. */
typedef struct sf_i2c_controller sf_i2c_controller_t;
extern const sf_i2c_controller_t sf_i2c1;
extern const sf_i2c_controller_t sf_i2c2;
extern const sf_i2c_controller_t sf_i2c3;
extern const sf_i2c_controller_t sf_i2c4;

typedef struct sf_i2c_bus *sf_i2c_bus_handle_t;

typedef struct {
    uint32_t clock_hz; /* Default SCL rate for this bus. */
} sf_i2c_bus_config_t;

/* Caller-owned value. Copies borrow the same open bus. The driver never
 * retains a pointer to this object or reserves its address. */
typedef struct {
    sf_i2c_bus_handle_t bus;
    uint16_t address;  /* Unshifted 7-bit address, 0x08..0x77. */
    uint32_t clock_hz; /* Zero inherits the bus default. */
} sf_i2c_device_t;

/* Route the pins before open. A single owner opens before sharing the bus,
 * quiesces all users before close and discards all borrowed values afterward.
 * Reopening the same controller may reuse the same bus handle. */
sf_err_t sf_i2c_open(const sf_i2c_controller_t *controller, const sf_i2c_bus_config_t *config,
                     sf_i2c_bus_handle_t *out);
sf_err_t sf_i2c_close(sf_i2c_bus_handle_t bus);

/* Synchronous, task context only. wait_ms bounds contention for the mutex.
 * An active interrupt transfer returns SF_ERR_BUSY regardless of wait_ms.
 * The bus time has a separate finite limit. Under an RTOS the calling task
 * sleeps until the controller interrupt. A combined transfer holds
 * the lock across both phases and uses repeated START without a STOP. */
sf_err_t sf_i2c_write(const sf_i2c_device_t *device, const void *data, size_t size,
                      uint32_t wait_ms);
sf_err_t sf_i2c_read(const sf_i2c_device_t *device, void *data, size_t size, uint32_t wait_ms);
sf_err_t sf_i2c_write_read(const sf_i2c_device_t *device, const void *tx, size_t tx_size, void *rx,
                           size_t rx_size, uint32_t wait_ms);
sf_err_t sf_i2c_read_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t *value,
                          uint32_t wait_ms);
sf_err_t sf_i2c_write_reg8(const sf_i2c_device_t *device, uint8_t reg, uint8_t value,
                           uint32_t wait_ms);

/* Task-context submissions try the mutex once. SF_OK borrows the buffers and
 * user context through one completion or cancellation. The device value can
 * be discarded immediately. A rejected submission never calls done.
 *
 * done runs in the controller IRQ at priority 5 and may run before submit
 * returns. Do not block or re-enter drivers there. Provide a task-side
 * deadline for unresponsive devices. No queue, DMA or automatic timeout. */
typedef void (*sf_i2c_done_t)(void *user, sf_err_t result);
sf_err_t sf_i2c_write_async(const sf_i2c_device_t *device, const void *data, size_t size,
                            sf_i2c_done_t done, void *user);
sf_err_t sf_i2c_read_async(const sf_i2c_device_t *device, void *data, size_t size,
                           sf_i2c_done_t done, void *user);
sf_err_t sf_i2c_write_read_async(const sf_i2c_device_t *device, const void *tx, size_t tx_size,
                                 void *rx, size_t rx_size, sf_i2c_done_t done, void *user);

/* Task context only. Cancels the current bus transaction without notification.
 * Completion can win the race before cancellation. SF_OK also covers an idle
 * open bus and guarantees no later callback from that transaction. */
sf_err_t sf_i2c_cancel(sf_i2c_bus_handle_t bus);

#ifdef __cplusplus
}
#endif
#endif
