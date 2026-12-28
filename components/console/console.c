#include "components/console/console.h"
#include "components/fault/fault.h"
#include "components/log/log.h"
#include "components/runtime/mutex.h"
#include <string.h>

enum { WAIT_MS = 50 };

static sf_uart_handle_t console;
static sf_mutex_t mutex;

sf_uart_handle_t sf_console_uart(void)
{
    return console;
}

sf_err_t sf_console_open(void)
{
    const sf_console_config_t *cfg = &sf_console_config;
    if (console || !sf_mutex_init(&mutex)) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t status = cfg->route ? cfg->route() : SF_OK;
    if (status == SF_OK) {
        /* Take over a UART that the boot ROM already runs at this rate, so
         * that a byte on the wire is not cut. Configure it in any other case. */
        sf_uart_config_t config = {.baud_rate = cfg->baud_rate, .inherit = true};
        status = sf_uart_open(cfg->controller, &config, &console);
        if (status == SF_ERR_INVALID_STATE) {
            config.inherit = false;
            status = sf_uart_open(cfg->controller, &config, &console);
        }
    }
    if (status != SF_OK) {
        sf_mutex_deinit(&mutex);
    }
    return status;
}

/* The console lock keeps a record whole across the inserted carriage returns. */
void sf_log_write(const char *line)
{
    if (!console || !sf_mutex_take(&mutex, WAIT_MS)) {
        return;
    }
    while (*line) {
        size_t length = strcspn(line, "\n");
        if (length) {
            sf_uart_write(console, line, length, WAIT_MS);
            line += length;
        }
        if (*line) {
            sf_uart_write(console, "\r\n", 2, WAIT_MS);
            ++line;
        }
    }
    sf_mutex_give(&mutex);
}

/* Poll the open UART. Its locks may belong to the faulting task. */
static void write_fault(const char *text)
{
    sf_uart_hw_write_string(sf_console_config.hw, text);
    sf_uart_hw_write_string(sf_console_config.hw, "\r");
}

void sf_fault_report(const sf_fault_record_t *record)
{
    if (console) {
        write_fault("\n");
        sf_fault_print(record, write_fault);
    }
}
