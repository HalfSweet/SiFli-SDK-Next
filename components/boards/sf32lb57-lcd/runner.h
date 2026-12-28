#ifndef SF32LB57_LCD_RUNNER_H
#define SF32LB57_LCD_RUNNER_H

#include "components/uart_driver/uart_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Borrowed by the application. The runner keeps the console for the exit marker. */
sf_uart_handle_t sf32lb57_lcd_runner_console(void);

#ifdef __cplusplus
}
#endif
#endif
