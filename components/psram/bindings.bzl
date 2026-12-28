"""Generate the board-selected PSRAM startup table."""

def psram_bindings(instances):
    """Emit one descriptor for each enabled PSRAM instance."""
    if not instances:
        return []
    lines = [
        '#include "components/psram/port.h"',
        "const sf_psram_config_t sf_psram_configs[] = {",
    ]
    for name in sorted(instances):
        device = instances[name]
        bank = device["bank"]
        lines.append('    {.name="%s", .controller=%d, .base=0x%xU, .size=%dU, .clock_hz=%dU, .start=%s_start},' % (
            name,
            device["bindings"]["controller"]["value"],
            bank["base"],
            bank["size"],
            bank["clock_hz"],
            bank["driver"],
        ))
    return lines + [
        "};",
        "sf_psram_info_t sf_psram_devices[%d];" % len(instances),
        "const size_t sf_psram_count = %d;" % len(instances),
    ]
