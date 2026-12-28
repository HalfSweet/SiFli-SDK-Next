#include "components/runtime/api.h"
#include "components/uart_driver/uart_driver.h"

/* No board routing. The model supplies one inherited 1 Mbaud UART, idle lines
 * and distinct RX data for all ports. */
int sf_app_main(void)
{
    const sf_uart_config_t inherited = {.baud_rate = 1000000, .inherit = true};
    sf_uart_config_t config = {.baud_rate = 1};
    sf_uart_handle_t handles[3];
    if (sf_uart_open(&sf_uart2, &config, &handles[1]) != SF_ERR_NOT_SUPPORTED) {
        return __LINE__;
    }
    config.baud_rate = 6000001;
    if (sf_uart_open(&sf_uart2, &config, &handles[1]) != SF_ERR_NOT_SUPPORTED) {
        return __LINE__;
    }
    if (sf_uart_open(&sf_uart1, &inherited, &handles[0]) != SF_OK) {
        return __LINE__;
    }
    config.baud_rate = 115200;
    if (sf_uart_open(&sf_uart2, &config, &handles[1]) != SF_OK) {
        return __LINE__;
    }
    config.baud_rate = 4000000;
    if (sf_uart_open(&sf_uart3, &config, &handles[2]) != SF_OK) {
        return __LINE__;
    }
    for (unsigned i = 0; i < 3; ++i) {
        uint8_t bytes[3];
        size_t n;
        if (sf_uart_read(handles[i], bytes, sizeof(bytes), &n, 0) != SF_OK || n != 2 ||
            bytes[0] != 0x80 + i || bytes[1] != 0 ||
            sf_uart_write(handles[i], bytes, n, 0) != SF_OK) {
            return __LINE__;
        }
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (sf_uart_close(handles[i]) != SF_OK) {
            return __LINE__;
        }
    }
    /* Explicitly configure USART1, then verify the ROM state is reusable. */
    config.baud_rate = 921600;
    if (sf_uart_open(&sf_uart1, &config, &handles[0]) != SF_OK ||
        sf_uart_write_string(handles[0], "ok", 0) != SF_OK || sf_uart_close(handles[0]) != SF_OK ||
        sf_uart_open(&sf_uart1, &inherited, &handles[0]) != SF_OK ||
        sf_uart_close(handles[0]) != SF_OK) {
        return __LINE__;
    }
    return 0;
}
