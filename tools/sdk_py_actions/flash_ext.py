"""Program, inspect and run verified product outputs."""

from pathlib import Path

import click
from serial.tools.list_ports import comports

from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.firmware import build_products, firmware_directory
from sdk_py_actions.options import (
    BUILD_TYPE,
    MODE,
    OPTIONAL_PRODUCT,
    PRESET,
    PRODUCT,
    TOOLCHAIN,
    resolve_product,
)
from tools.ble57 import run_installed
from tools.config import ConfigError, Resolver
from tools.coremark57 import run_xip
from tools.flash import flash
from tools.monitor import monitor
from tools.project import discover_project
from tools.ram57 import probe, run_ram
from tools.simulate import simulate

EXTENSION_ID = "flash"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None

PORT = {"names": ["--port"], "metavar": "DEVICE", "help": "USB-UART device of the board."}


def register(registry: CommandRegistry):
    registry.command(
        "flash",
        program,
        help="Program and verify a NOR product via UART (sftool) or SF32LB57x USB flash stub.",
        arguments=[PRODUCT],
        options=[
            PORT,
            {
                "names": ["--interface"],
                "type": click.Choice(["uart", "usb"], case_sensitive=False),
                "default": "uart",
                "show_default": True,
                "help": "Download interface: uart (sftool) or usb (SF32LB57x signed CherryUSB flash stub).",
            },
            {
                "names": ["--stub"],
                "type": click.Path(exists=True, dir_okay=False, path_type=Path),
                "default": None,
                "help": "Signed SF32LB57x USB flash stub binary (defaults to building sf32lb57_usb:app_sign).",
            },
            {
                "names": ["--root-key"],
                "type": click.Path(exists=True, dir_okay=False, path_type=Path),
                "default": None,
                "help": "32-byte AES-256 root key for signing/verifying the SF32LB57x USB flash stub.",
            },
            {
                "names": ["--dry-run"],
                "is_flag": True,
                "help": "Verify artifacts without opening a device.",
            },
            {"names": ["--app-only"], "is_flag": True, "help": "Keep the installed FTAB and BL2."},
            {
                "names": ["--backup"],
                "is_flag": True,
                "help": "Back up NOR, preserve partial sectors and verify readback.",
            },
            {
                "names": ["--baseline"],
                "type": click.Path(path_type=Path),
                "help": "Require exact contents of an inspected NOR backup before changing layouts.",
            },
            {
                "names": ["--monitor", "show_console"],
                "is_flag": True,
                "help": "Restart the board afterwards and show its console.",
            },
            PRESET,
            MODE,
            TOOLCHAIN,
            BUILD_TYPE,
        ],
    )
    registry.command(
        "monitor",
        show,
        help=(
            "Show the console of a board until Ctrl-C and send typed text. "
            "The last build supplies the baud rate and the function names in fault records."
        ),
        arguments=[OPTIONAL_PRODUCT],
        options=[
            PORT,
            {
                "names": ["--baud", "baud_rate"],
                "type": click.IntRange(min=1),
                "help": "Baud rate. Defaults to the console of the last build or 1000000.",
            },
            {
                "names": ["--reset"],
                "is_flag": True,
                "help": "Restart the chip first to show its output from the beginning.",
            },
            {
                "names": ["--timestamps"],
                "is_flag": True,
                "help": "Start each line with the seconds since the start of the monitor.",
            },
        ],
    )
    registry.command(
        "probe",
        identify,
        help="Read the SF32LB57 chip ID and boot address.",
        options=[{**PORT, "required": True}],
    )
    registry.command(
        "run",
        run,
        help="Run QEMU or SF32LB57 SRAM, or reset and check installed BLE or CoreMark firmware.",
        arguments=[PRODUCT],
        options=[
            PORT,
            {
                "names": ["--timeout"],
                "type": click.IntRange(min=1),
                "help": "Override the serial timeout in seconds.",
            },
            PRESET,
            MODE,
            TOOLCHAIN,
            BUILD_TYPE,
        ],
    )


def program(
    sdk_ctx,
    product,
    port,
    interface,
    stub,
    root_key,
    dry_run,
    baseline,
    backup,
    app_only,
    show_console,
    toolchain,
    build_type,
    preset,
    mode,
):
    interface = interface.lower()
    if interface == "uart":
        if stub is not None or root_key is not None:
            raise click.UsageError("--stub and --root-key require --interface usb")
        if bool(port) == bool(dry_run):
            raise click.UsageError("Specify exactly one of --port DEVICE or --dry-run")
    else:
        if port and dry_run:
            raise click.UsageError("Specify at most one of --port DEVICE or --dry-run")
        if show_console:
            raise click.UsageError("--monitor requires --interface uart")
    if dry_run and show_console:
        raise click.UsageError("--monitor requires --port DEVICE")
    if sum(map(bool, (app_only, backup, baseline))) > 1:
        raise click.UsageError("--app-only, --backup and --baseline are mutually exclusive")
    if mode == "sram":
        raise click.UsageError("flash requires XIP. Use run --mode sram for a volatile load.")
    target = product.selected_target()
    plan = Resolver().resolve(product.source, preset=preset, target=target, mode=mode).plan
    if plan["mode"] != "xip":
        raise ConfigError("flash requires an XIP product on a supported NOR board")
    folder = build_products(
        sdk_ctx,
        {product: target},
        toolchain=toolchain,
        preset=preset,
        mode=mode,
        build_type=build_type,
    )[product]
    flash(
        product,
        folder,
        port,
        dry_run,
        baseline,
        backup=backup,
        app_only=app_only,
        interface=interface,
        stub=stub,
        root_key=root_key,
        toolchain=toolchain,
        preset=preset,
        target=target,
        mode=mode,
    )
    if show_console:
        monitor(port, folder, reset=True)


def show(sdk_ctx, product, port, baud_rate, reset, timestamps):
    if not port:
        found = ", ".join(sorted(item.device for item in comports())) or "none"
        raise click.UsageError(f"Select the board with --port DEVICE. Serial ports: {found}")
    folder = None
    if product or discover_project(Path.cwd()):
        folder = firmware_directory(sdk_ctx, resolve_product(product))
        if not (folder / "firmware.plan.json").is_file():
            folder = None
    monitor(port, folder, baud_rate=baud_rate, reset=reset, timestamps=timestamps)


def identify(sdk_ctx, port):
    probe(port)


def run(sdk_ctx, product, port, timeout, toolchain, build_type, preset, mode):
    target = product.selected_target()
    resolved = Resolver().resolve(product.source, preset=preset, target=target, mode=mode)
    plan = resolved.plan
    if timeout is not None and (not port or timeout < 1):
        raise ConfigError("--timeout requires --port and a positive number of seconds")
    timeout = timeout or resolved.run_timeout_s
    sf57 = plan["soc"] == "sf32lb57x"
    if plan["mode"] == "xip":
        if sf57 and "coremark" in plan["images"]["app"]["instances"]:
            if not port:
                raise ConfigError("use --port to reset and test the installed CoreMark image")
            return run_xip(plan["images"]["app"], port, timeout or 50, toolchain)
        if sf57 and plan["images"].get("lcpu", {}).get("rom") == "bluetooth":
            if not port:
                raise ConfigError("use --port to reset and test the installed BLE firmware")
            return run_installed(plan, port, timeout or 20)
        raise ConfigError(
            "XIP product: use flash --dry-run to inspect the programming set, "
            "or run --mode sram --port DEVICE to load a temporary SRAM image."
        )
    if plan["board"] is None:
        raise ConfigError(
            f"{plan['part']}: use sdk.py build and a debugger or SRAM loader for this part"
        )
    if sf57 and len(plan["images"]) > 1:
        raise ConfigError(
            "The standalone dual SRAM bundle requires an external loader. For Bluetooth use sf32lb57_lcd_ble or sf32lb57_lcd_gatt. "
            "Verify the SDK example with bazel test //tests:sf32lb57_lcd_dual_test"
        )
    folder = build_products(
        sdk_ctx,
        {product: target},
        toolchain=toolchain,
        preset=preset,
        mode=mode,
        build_type=build_type,
    )[product]
    if port is None:
        simulate(product.source, folder, preset=preset, target=target, mode=mode)
    else:
        run_ram(
            product.source,
            folder,
            port,
            timeout or 15,
            toolchain,
            preset=preset,
            target=target,
            mode=mode,
        )
