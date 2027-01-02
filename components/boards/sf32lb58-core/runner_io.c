#include "components/boards/sf32lb58-core/runner_io.h"
#include "components/boards/sf32lb58-core/runner.h"
#include "components/cmsis/cm33.h"
#include "components/log/log.h"
#include "components/uart/uart.h"

static sf_uart_handle_t console;

sf_uart_handle_t sf32lb58_core_runner_console(void)
{
    return console;
}

#ifdef SF32LB58_CORE_SHARED_CONSOLE
#include "components/console/console.h"

static sf_err_t open_console(void)
{
    console = sf_console_uart();
    return console ? SF_OK : SF_ERR_INVALID_STATE;
}
#else
#include "components/boards/sf32lb58-core/console.h"
#include "components/fault/fault.h"

static sf_err_t open_console(void)
{
    return sf32lb58_core_console_open(&console);
}

void sf_log_write(const char *line)
{
    if (console) {
        sf_uart_write_string(console, line, 50);
    }
}

/* Poll the open console. The driver lock may belong to the faulting task. */
static void write_fault(const char *text)
{
    sf_uart_hw_write_string(&sf_uart_hw1, text);
}

void sf_fault_report(const sf_fault_record_t *record)
{
    if (console) {
        sf_fault_print(record, write_fault);
    }
}
#endif

int sf32lb58_core_runner_connect(void)
{
    if (open_console() != SF_OK) {
        return 2;
    }
    uint32_t origin = SCB->VTOR;
    char text[] = "00000000\n";
    for (int i = 7; i >= 0; --i) {
        text[i] = "0123456789abcdef"[origin & 15u];
        origin >>= 4;
    }
    sf_log_write("\nSiFli SDK Next | SF32LB58-CORE SRAM | VTOR 0x");
    sf_log_write(text);
    sf_log_write("SF32LB58-CORE START\n");
    return 0;
}

int sf32lb58_core_runner_report(int status)
{
    if (!console) {
        (void)open_console();
    }
    if (status == 0) {
        sf_log_write("SF32LB58-CORE PASS\n");
    } else {
        char buf[16];
        char *p = buf + sizeof(buf);
        unsigned v = status < 0 ? 0u - (unsigned)status : (unsigned)status;
        *--p = '\0';
        *--p = '\n';
        do {
            *--p = (char)('0' + (v % 10u));
            v /= 10u;
        } while (v);
        if (status < 0) {
            *--p = '-';
        }
        sf_log_write("SF32LB58-CORE FAIL status=");
        sf_log_write(p);
    }
    return status;
}
