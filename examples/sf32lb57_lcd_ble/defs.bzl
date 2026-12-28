"""Bind the single HCI host and the independently configurable RGB outputs."""

def beacon_bindings(instances):
    """Generate application data for one controller and optional pulse instances.

    Args:
        instances: Validated component configurations for the HCPU.
    Returns:
        C definitions for the application.
    """
    if instances.keys() != ["beacon"]:
        fail("sf32lb57_lcd_ble requires one bluetooth.beacon instance")
    host = instances["beacon"]
    return [
        '#include "components/bluetooth/beacon.h"',
        "const sf_ble_config_t beacon_config = {",
        "  .name = {},".format(json.encode(host["config"]["local_name"])),
        "  .interval = {},".format(host["derived"]["interval_units"]),
        "  .scan_ms = {},".format(host["config"]["scan_ms"]),
        "};",
        "",
    ]
