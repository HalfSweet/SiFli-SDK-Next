#include "components/boards/sf32lb57-lcd/console.h"

sf_err_t sf32lb57_lcd_console_open(sf_uart_handle_t *out)
{
    static const sf_uart_config_t config = {.baud_rate = 1000000, .inherit = true};
    return sf_uart_open(&sf_uart1, &config, out);
}
