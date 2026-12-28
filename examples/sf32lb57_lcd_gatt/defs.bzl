"""GAP configuration for the UART echo service."""

def gatt_bindings(instances):
    """Generate the local name and connectable advertising interval."""
    if instances.keys() != ["peripheral"]:
        fail("sf32lb57_lcd_gatt requires one ble_host.peripheral instance")
    host = instances["peripheral"]
    return [
        "const char gap_name[] = {};".format(json.encode(host["config"]["local_name"])),
        "const uint16_t adv_interval = {};".format(host["derived"]["interval_units"]),
    ]
