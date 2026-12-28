"""Static C bindings for the pulse component."""

def pulse_bindings(pulses):
    """Emit a C array for the active pulse instances.

    Args:
        pulses: Active instances of this component.

    Returns:
        Lines defining the array and its element count.
    """
    lines = [
        '#include "components/pulse/pulse.h"',
        "const sf_pulse_t app_pulses[] = {",
    ]
    for name in sorted(pulses):
        item = pulses[name]
        cfg = item["config"]
        times = item["derived"]
        lines.append("    {{ .pin = {}U, .high_ms = {}U, .low_ms = {}U, .cycles = {}U, .trace = {}, .rising_only = {} }},".format(
            item["bindings"]["output"]["value"],
            times["high_ms"],
            times["low_ms"],
            cfg["cycles"],
            int(cfg["trace"]),
            int(cfg["rising_only"]),
        ))
    if not pulses:
        lines.append("    {0},")
    return lines + ["};", "const uint32_t app_pulse_count = {}U;".format(len(pulses)), ""]
