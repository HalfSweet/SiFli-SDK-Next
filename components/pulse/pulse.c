#include "components/pulse/pulse.h"
#include "components/output/output.h"
#include "components/runtime/time.h"

#ifdef SF_PULSE_TRACE
#include "components/pulse/trace.h"
#endif

static bool set_level(const sf_pulse_t *pulse, bool high)
{
    bool latched;
    if (!sf_output_write(pulse->pin, high) || !sf_output_latch(pulse->pin, &latched) ||
        latched != high) {
        return false;
    }
#ifdef SF_PULSE_TRACE
    if (pulse->trace && (high || !pulse->rising_only)) {
        sf_trace_edge(pulse->pin, high);
    }
#endif
    sf_sleep_ms(high ? pulse->high_ms : pulse->low_ms);
    return true;
}

static inline bool emit(const sf_pulse_t *pulse)
{
    for (uint32_t i = 0; i < pulse->cycles; ++i) {
        if (!set_level(pulse, true) || !set_level(pulse, false)) {
            sf_output_write(pulse->pin, false);
            return false;
        }
    }
    return true;
}

bool sf_pulse_run(const sf_pulse_t *pulse)
{
    return sf_output_open(pulse->pin) && emit(pulse);
}

bool sf_pulse_emit(const sf_pulse_t *pulse)
{
    return emit(pulse);
}
