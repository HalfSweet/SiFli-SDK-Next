#include "components/app_entry/runner.h"
#include "components/fault/fault.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include <clang_ti_semihost.h>

/* QEMU only. These latches deliberately model no SiFli electrical behaviour. */
static volatile uint32_t latches;
static volatile uint32_t data_sentinel = 0x512abcdeu;

void sf_log_write(const char *line)
{
    ARMSemihost_Call(SYS_WRITE0, (int32_t)(uintptr_t)line);
}

int sf_runner_finish(int status)
{
    sf_log_write(status == 0 ? "PASS\n" : "FAIL\n");
    uint32_t args[] = {0x20026u, (uint32_t)status};
    ARMSemihost_Call(SYS_EXIT_EXTENDED, (int32_t)(uintptr_t)args);
    for (;;) {
    }
}

void sf_fault_report(const sf_fault_record_t *record)
{
    sf_fault_print(record, sf_log_write);
    sf_runner_finish(3);
}

int sf_runner_start(void)
{
    return latches == 0 && data_sentinel == 0x512abcdeu ? 0 : 2;
}

bool sf_output_open(uint32_t pin)
{
    return sf_output_write(pin, false);
}

bool sf_output_write(uint32_t pin, bool high)
{
    if (pin >= 3) {
        return false;
    }
    if (high) {
        latches |= 1u << pin;
    } else {
        latches &= ~(1u << pin);
    }
    return true;
}

bool sf_output_latch(uint32_t pin, bool *high)
{
    if (pin >= 3 || !high) {
        return false;
    }
    *high = (latches & (1u << pin)) != 0;
    return true;
}
