"""Generate the console's UART selection and pad routing."""

def console_bindings(instances):
    """An image has one console, because logs, printf and faults share it."""
    if not instances:
        return []
    if len(instances) > 1:
        fail("An image accepts one console, got " + ", ".join(instances.keys()))
    console = instances.values()[0]
    cfg = console["config"]
    number = console["bindings"]["uart"]["value"]
    lines = ['#include "components/console/console.h"']
    route = "NULL"
    if "tx" in cfg:
        route = "sf_console_route"
        lines += [
            '#include "components/pinmux/pinmux.h"',
            # The SF57 any-pad signals are named UART. USART1 is a direct route on PA18 and PA19.
            "#if SF_PINMUX_TARGET / 100 == 57",
            "#define SF_CONSOLE_SIGNAL(name) SF_UART##name",
            "#else",
            "#define SF_CONSOLE_SIGNAL(name) SF_USART##name",
            "#endif",
            "static sf_err_t sf_console_route(void)",
            "{",
        ]
        if "rx" in cfg:
            lines += [
                "    sf_err_t status = sf_pin_configure(SF_%s, &(sf_pin_config_t){" % cfg["rx"],
                "        .signal = SF_CONSOLE_SIGNAL(%d_RXD), .pull = SF_PULL_UP, .input = SF_INPUT_ENABLE});" % number,
                "    if (status != SF_OK) {",
                "        return status;",
                "    }",
            ]
        lines += [
            "    return sf_pin_configure(SF_%s, &(sf_pin_config_t){" % cfg["tx"],
            "        .signal = SF_CONSOLE_SIGNAL(%d_TXD), .pull = SF_PULL_NONE});" % number,
            "}",
        ]
    return lines + [
        "const sf_console_config_t sf_console_config = {",
        "    .controller = &sf_uart%d, .hw = &sf_uart_hw%d, .baud_rate = %dU, .route = %s," % (
            number,
            number,
            cfg["baud_rate"],
            route,
        ),
        "};",
    ]
