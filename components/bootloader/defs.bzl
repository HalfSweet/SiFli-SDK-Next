"""Attach the generated PTAB layout and any clock setup required by BL2."""

load("//bazel:product.bzl", "firmware_image")

def bootloader_image(plan, layout):
    """Configure the SRAM loader for the selected XIP application."""
    # The NOR gets a clock of its own, so that the application can change HCLK.
    deps = [layout, Label("//components/clock:nor")]
    if "ota" in plan["ptab"]:
        deps.extend([
            Label("//components/flash:sf57"),
            Label("//components/ota:record"),
        ])
    return firmware_image(deps = deps)
