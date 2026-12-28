#ifndef SF_UART_DRIVER_H
#define SF_UART_DRIVER_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_uart_controller sf_uart_controller_t;
extern const sf_uart_controller_t sf_uart1;
extern const sf_uart_controller_t sf_uart2;
extern const sf_uart_controller_t sf_uart3;

typedef struct sf_uart *sf_uart_handle_t;

typedef struct {
    uint32_t baud_rate;
    bool inherit; /* Validate an existing 8N1 configuration without changing it. */
} sf_uart_config_t;

/* Route the pins before opening. Both modes require exclusive ownership and
 * reject active DMA requests or enabled interrupts. The owner opens once,
 * shares the handle and closes it after all users stop. Only success sets *out. */
sf_err_t sf_uart_open(const sf_uart_controller_t *controller, const sf_uart_config_t *config,
                      sf_uart_handle_t *out);
sf_err_t sf_uart_close(sf_uart_handle_t uart);

/* Application tasks may share a handle. wait_ms bounds lock contention only,
 * from zero (try once) to SF_DRIVER_MAX_WAIT_MS. TX polls each byte and waits
 * for transmission complete. A timeout can leave a partial packet on the wire. */
sf_err_t sf_uart_write(sf_uart_handle_t uart, const void *data, size_t length, uint32_t wait_ms);
sf_err_t sf_uart_write_string(sf_uart_handle_t uart, const char *text, uint32_t wait_ms);

/* Drain available bytes up to capacity. An empty FIFO returns SF_OK and zero
 * bytes. On SF_ERR_IO, *received counts the valid prefix before a line error. */
sf_err_t sf_uart_read(sf_uart_handle_t uart, void *data, size_t capacity, size_t *received,
                      uint32_t wait_ms);

#ifdef __cplusplus
}
#endif
#endif
