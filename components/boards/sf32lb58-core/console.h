#ifndef SF32LB58_CORE_CONSOLE_H
#define SF32LB58_CORE_CONSOLE_H

#include "components/uart_driver/uart_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Configures PA31 (USART1_TXD) / PA32 (USART1_RXD) and opens USART1 at 1 Mbps.
 * Close with sf_uart_close(). */
sf_err_t sf32lb58_core_console_open(sf_uart_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
