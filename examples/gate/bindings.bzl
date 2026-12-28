"""Emit only the application-local gate configuration."""

def gate_bindings(instances):
    """Require exactly the status output declared in our product."""
    if instances.keys() != ["status"]:
        fail("application requires gate.status")
    gate = instances["status"]
    return [
        "const uint32_t gate_pin = {}U;".format(gate["bindings"]["output"]["value"]),
        "const uint32_t gate_ms = {}U;".format(gate["config"]["delay_ms"]),
    ]
