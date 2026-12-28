#include "components/pulse/trace.h"
#include "components/log/log.h"

void sf_trace_edge(uint32_t pin, bool high)
{
    /* Decimal uint32_t, without pulling formatted I/O into a bare image. */
    char line[] = "P0000000000=0\n";
    char *digit = line + 11;
    line[12] = high ? '1' : '0';
    do {
        *--digit = (char)('0' + pin % 10u);
        pin /= 10u;
    } while (pin != 0);
    *--digit = 'P';
    sf_log_write(digit);
}
