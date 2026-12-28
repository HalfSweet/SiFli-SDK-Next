#include "components/boards/sf32lb57-lcd/runner_io.h"
#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/cmsis/cm33.h"
#include "components/log/log.h"
#include "components/uart/uart.h"

static sf_uart_handle_t console;

sf_uart_handle_t sf32lb57_lcd_runner_console(void)
{
    return console;
}

#ifdef SF32LB57_LCD_SHARED_CONSOLE
/* The image's console component already owns the UART, log and fault output. */
#include "components/console/console.h"

static sf_err_t open_console(void)
{
    console = sf_console_uart();
    return console ? SF_OK : SF_ERR_INVALID_STATE;
}
#else
#include "components/boards/sf32lb57-lcd/console.h"
#include "components/fault/fault.h"

static sf_err_t open_console(void)
{
    return sf32lb57_lcd_console_open(&console);
}

void sf_log_write(const char *line)
{
    if (console) {
        sf_uart_write_string(console, line, 50);
    }
}

/* Poll the open console. The driver's lock may belong to the faulting task. */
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

int sf32lb57_lcd_runner_connect(void)
{
    if (open_console() != SF_OK) {
        return 2;
    }
#ifdef SF32LB57_LCD_XIP
    /* The startup vector is the first word in the linked code region. */
    uint32_t origin = SCB->VTOR;
    char text[] = "00000000\n";
    for (int i = 7; i >= 0; --i) {
        text[i] = "0123456789abcdef"[origin & 15];
        origin >>= 4;
    }
    sf_log_write("SiFli SDK Next | SF32LB57-LCD FLASH | XIP 0x");
    sf_log_write(text);
#else
    if (!sf_uart_hw_wait_byte(&sf_uart_hw1, 'Z')) {
        return 2;
    }
    sf_log_write("SF32LB57-LCD START\n");
#endif
    return 0;
}

int sf32lb57_lcd_runner_report(int status)
{
    sf_log_write(status == 0 ? "SF32LB57-LCD PASS\n" : "SF32LB57-LCD FAIL\n");
    return status;
}
