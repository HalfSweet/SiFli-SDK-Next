"""Emit SPI controller and protocol settings. C callers supply chip select."""

def spi_master_bindings(instances):
    """Emit one controller configuration per bus. Devices share the claim."""
    lines = ['#include "components/spi_master/spi_master.h"']
    for name in sorted(instances):
        config = instances[name]["config"]
        port = instances[name]["bindings"]["controller"]
        number = port["value"]
        if number not in (1, 2) or port["resource"] != "peripheral:SPI%d" % number:
            fail("Expected SPI1 or SPI2, got %s" % port)
        lines.append("const sf_spi_controller_t *const app_spi_%s_controller = &sf_spi%d;" % (name, number))
        lines.append("const sf_spi_bus_config_t app_spi_%s_bus = {" % name)
        lines.append("    .loopback = %d, .dma = %d," % (
            int(config["loopback"]),
            int(config["dma"]),
        ))
        lines.append("};")
    return lines

def spi_device_bindings(instances):
    """Emit mode and clock limits. Set the bus and optional external CS in a local copy."""
    lines = ['#include "components/spi_master/spi_master.h"']
    for name in sorted(instances):
        config = instances[name]["config"]
        lines.append("const sf_spi_device_t app_spi_%s_device = {" % name)
        lines.append("    .mode = %d, .clock_hz = %d," % (
            config["mode"],
            config["clock_hz"],
        ))
        lines.append("};")
    return lines
