#include "components/pulse/pulse.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include "components/runtime/api.h"

extern const sf_pulse_t app_pulses[];
extern const uint32_t app_pulse_count;

int sf_app_main(void)
{
    if (!app_pulse_count) {
        return 1;
    }
    for (uint32_t i = 0; i < app_pulse_count; ++i) {
        if (!sf_output_open(app_pulses[i].pin)) {
            return 1;
        }
    }

    for (;;) {
        sf_log_write("SF32LB57-LCD RGB\n");
        for (uint32_t i = 0; i < app_pulse_count; ++i) {
            if (!sf_pulse_emit(&app_pulses[i])) {
                return 1;
            }
        }
        sf_log_write("SF32LB57-LCD CYCLE OK\n");
    }
}
