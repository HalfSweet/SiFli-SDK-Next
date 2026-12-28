#ifndef SF_CONSOLE_H
#define SF_CONSOLE_H

#include "components/uart_driver/uart_driver.h"
#include "components/uart/uart.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Emitted from the image's console instance. */
typedef struct {
    const sf_uart_controller_t *controller;
    const sf_uart_hw_t *hw; /* The same controller, for polling in a fault. */
    uint32_t baud_rate;
    sf_err_t (*route)(void); /* NULL keeps the pads as the boot ROM left them. */
} sf_console_config_t;
extern const sf_console_config_t sf_console_config;

/* The standard entry calls this once, before static constructors. The
 * application still starts if it fails, and all output is discarded. */
sf_err_t sf_console_open(void);

/* Borrow the open UART, for example to read input. NULL without a console.
 * Never close it. */
sf_uart_handle_t sf_console_uart(void);

#ifdef __cplusplus
}
#endif
#endif
