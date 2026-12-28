#include "components/gate/gate.h"
#include "components/pulse/pulse.h"
#include "components/runtime/api.h"

extern const uint32_t gate_pin, gate_ms;
extern const sf_pulse_t app_pulses[];
extern const uint32_t app_pulse_count;

int sf_app_main(void)
{
    for (uint32_t i = 0; i < app_pulse_count; ++i) {
        if (!sf_pulse_run(&app_pulses[i])) {
            return 1;
        }
    }
    return gate_run(gate_pin, gate_ms) ? 0 : 1;
}
