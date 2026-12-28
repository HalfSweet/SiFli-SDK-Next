#ifndef SF_SPI_MASTER_H
#define SF_SPI_MASTER_H

#include "components/driver/error.h"
#include "components/driver/event.h"
#include "components/spi/cs.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_spi_controller sf_spi_controller_t;
extern const sf_spi_controller_t sf_spi1;
extern const sf_spi_controller_t sf_spi2;

typedef struct sf_spi_bus *sf_spi_bus_handle_t;

typedef struct {
    bool loopback; /* Internal test path. Leave cs zeroed. */
    bool dma;      /* Reserve an RX and a TX channel for this bus. */
} sf_spi_bus_config_t;

/* Caller-owned device value. Configure each external CS initially inactive.
 * The caller assigns a distinct chip select to each physical device. */
typedef struct {
    sf_spi_bus_handle_t bus;
    uint8_t mode;      /* 0..3, CPOL in bit 1 and CPHA in bit 0. */
    uint32_t clock_hz; /* Maximum serial clock in Hz. */
    sf_spi_cs_t cs;    /* External bus only. */
} sf_spi_device_t;

/* One owner opens before sharing, then quiesces users and stops streams before
 * close. Discard all borrowed device values when closing the bus. */
sf_err_t sf_spi_open(const sf_spi_controller_t *controller, const sf_spi_bus_config_t *config,
                     sf_spi_bus_handle_t *out);
sf_err_t sf_spi_close(sf_spi_bus_handle_t bus);

/* Synchronous full-duplex bytes, MSB first. One CS assertion covers size bytes.
 * wait_ms bounds bus contention only. Polling also accepts tx == rx, a null tx
 * (send 0xff) or a null rx (discard). DMA needs two disjoint DMA-accessible buffers. */
sf_err_t sf_spi_transfer(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                         uint32_t wait_ms);

/* Start from a task or the main loop. DMA requires two disjoint DMA-accessible buffers.
 * The callback runs in a DMA or SPI interrupt and must not call SPI APIs. One shot
 * ends with DONE or ERROR. A circular stream requires two equal nonempty halves
 * and reports RX HALF and FULL until stopped or ERROR. Keep the device at a stable
 * address and its fields and TX unchanged. Retain both buffers, CS context and
 * callback context until the terminal callback returns or a successful stop. */
sf_err_t sf_spi_transfer_async(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                               sf_dma_callback_t callback, void *user);
sf_err_t sf_spi_start_circular(const sf_spi_device_t *device, const void *tx, void *rx, size_t size,
                               sf_dma_callback_t callback, void *user);

/* Silent, idempotent cancellation from a task or main loop. Pass the exact
 * device object used to start the transfer. The current frame may be truncated. */
sf_err_t sf_spi_stop(const sf_spi_device_t *device);

#ifdef __cplusplus
}
#endif
#endif
