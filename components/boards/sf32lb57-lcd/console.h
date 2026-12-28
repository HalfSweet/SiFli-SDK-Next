#ifndef SF32LB57_LCD_CONSOLE_H
#define SF32LB57_LCD_CONSOLE_H

#include "components/uart_driver/uart_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Requires a ROM handoff with USART1 ready. Close with sf_uart_close(). */
sf_err_t sf32lb57_lcd_console_open(sf_uart_handle_t *out);

#ifdef __cplusplus
}
#endif
#endif
