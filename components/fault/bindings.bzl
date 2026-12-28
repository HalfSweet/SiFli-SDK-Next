"""Emit the image's action after a fault."""

def fault_bindings(instances):
    """The policy instance selects a CPU reset. Halting needs no data."""
    if len(instances) > 1:
        fail("An image accepts one fault policy, got " + ", ".join(instances.keys()))
    if not instances or instances.values()[0]["config"]["action"] == "halt":
        return []
    return [
        "#include <stdbool.h>",
        "const bool sf_fault_resets = true;",
    ]
