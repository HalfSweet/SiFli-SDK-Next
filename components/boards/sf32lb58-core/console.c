#include "components/boards/sf32lb58-core/console.h"
#include "components/pinmux/pinmux.h"

sf_err_t sf32lb58_core_console_open(sf_uart_handle_t *out)
{
    if (!out) {
        return SF_ERR_INVALID_ARG;
    }
    static const sf_pin_config_t tx = {
        .signal = SF_USART1_TXD, .pull = SF_PULL_UP, .input = SF_INPUT_DISABLE};
    static const sf_pin_config_t rx = {
        .signal = SF_USART1_RXD, .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE};
    sf_err_t err = sf_pin_configure(SF_PA31, &tx);
    if (err != SF_OK) {
        return err;
    }
    err = sf_pin_configure(SF_PA32, &rx);
    if (err != SF_OK) {
        return err;
    }
    static const sf_uart_config_t config = {.baud_rate = 1000000, .inherit = false};
    return sf_uart_open(&sf_uart1, &config, out);
}
