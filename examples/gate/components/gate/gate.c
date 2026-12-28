#include "gate.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include "components/runtime/time.h"

bool gate_run(uint32_t pin, uint32_t delay_ms)
{
    if (!sf_output_open(pin)) {
        return false;
    }
    bool ok = sf_output_write(pin, true);
    sf_sleep_ms(delay_ms);
    bool latched;
    ok = ok && sf_output_latch(pin, &latched) && latched;
    ok = sf_output_write(pin, false) && ok;
    if (ok) {
        sf_log_write("GATE\n");
    }
    return ok;
}
