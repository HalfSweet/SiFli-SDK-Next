#ifndef SF_UART_DMA_H
#define SF_UART_DMA_H

#include "components/uart_driver/uart_driver.h"
#include "components/driver/event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Synchronous UART TX using a temporary lease from the initialized DMA pool.
 * Pass 1..65535 bytes in DMA-accessible memory. Keep them unchanged until return.
 * wait_ms limits contention with other UART operations. A failure can leave a
 * partial packet on the wire. */
sf_err_t sf_uart_write_dma(sf_uart_handle_t uart, const void *data, size_t size, uint32_t wait_ms);

/* Start from task or main-loop context. One TX and one RX can run concurrently.
 * Callbacks run in interrupt context. DONE means all bytes received or the last
 * stop bit sent. ERROR ends the operation. Keep buffers live until completion
 * or a successful stop. Circular buffers need two equal, nonempty halves. */
sf_err_t sf_uart_write_async(sf_uart_handle_t uart, const void *data, size_t size,
                             sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_read_async(sf_uart_handle_t uart, void *data, size_t size, sf_dma_callback_t cb,
                            void *user);
sf_err_t sf_uart_start_tx_circular(sf_uart_handle_t uart, const void *data, size_t size,
                                   sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_start_rx_circular(sf_uart_handle_t uart, void *data, size_t size,
                                   sf_dma_callback_t cb, void *user);

/* Silent and idempotent. Bytes already queued in the UART may still be sent. */
sf_err_t sf_uart_stop_tx(sf_uart_handle_t uart);
sf_err_t sf_uart_stop_rx(sf_uart_handle_t uart);

#ifdef __cplusplus
}
#endif
#endif
