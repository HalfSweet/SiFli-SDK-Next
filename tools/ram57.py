"""Load a verified sf32lb57-lcd product into volatile HCPU SRAM, then restart the board."""

import io
import struct
from pathlib import Path

from elftools.common.exceptions import ELFError
from elftools.elf.elffile import ELFFile

from .config import ConfigError
from .coremark57 import check_result
from .dma_probe import UartDmaProbe
from .pack import load_image
from .project import built_product
from .serial57 import (
    CFSR,
    CODE,
    HFSR,
    VTOR,
    RamLayout,
    connect,
    read_console,
    verify_dll1,
)


def probe(port: str):
    with connect(port) as link:
        link.identify(series=None, any_package=True)


def _status_addresses(symbols, layout=RamLayout.STANDARD):
    data, stack = layout.value
    addresses = []
    for name in ("sf_exit_status", "sf_verified_edges"):
        entries = symbols.get_symbol_by_name(name) if symbols else None
        # A program that never uses the output interface can drop its readback counter.
        if not entries and name == "sf_verified_edges":
            continue
        if not entries or len(entries) != 1:
            raise ValueError(f"expected one {name} symbol")
        addr = entries[0]["st_value"]
        if entries[0]["st_size"] != 4 or addr % 4 or not data <= addr <= stack - 4:
            raise ValueError(f"invalid address or size for {name}")
        addresses.append(addr)
    return addresses


def _image(
    product,
    folder,
    *,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    plan, payloads, manifest = built_product(
        product, folder, preset=preset, target=target, mode=mode
    )
    if plan["soc"] != "sf32lb57x" or set(payloads) != {"app"}:
        raise ConfigError("--port requires an SF32LB57 product with one app image")
    image = plan["images"]["app"]
    if (
        image["core"] != "hcpu"
        or image["processor"] != "cortex_m33"
        or image["clock_hz"] != 48_000_000
    ):
        raise ConfigError("SF32LB57 requires a Cortex-M33 HCPU and 48 MHz handoff")
    layout = RamLayout.select(image["code"], image["ram"])
    layout.vectors(payloads["app"])

    raw = (folder / "firmware_app.elf").read_bytes()
    try:
        payload, info = load_image("app", image, raw)
        if info != manifest["images"]["app"] or payload != payloads["app"]:
            raise ValueError("app ELF differs from verified bundle")
        symbols = ELFFile(io.BytesIO(raw)).get_section_by_name(".symtab")
        addresses = _status_addresses(symbols, layout)
        if not symbols.get_symbol_by_name("sf32lb57_lcd_runner_connect"):
            raise ValueError("link the SF32LB57-LCD runner or blink_runner for --port")
    except (ValueError, ELFError, struct.error) as exc:
        raise ConfigError(f"invalid SF32LB57 ELF: {exc}") from exc
    print(f"{plan['board'] or plan['part']}/app · HCPU · {image['runtime']} · RAM only", flush=True)
    return payload, addresses, image, layout


def _observe(link, addresses, timeout, *, on_line=None):
    lines, elapsed = read_console(link, timeout, on_line=on_line)
    outcome = lines[-1] if lines else None
    link.enter()
    vtor, cfsr, hfsr, status, *counters = (link.read(a) for a in (VTOR, CFSR, HFSR, *addresses))
    levels = f"{counters[0]} verified levels · " if counters else ""
    summary = (
        f"{elapsed:.3f} s · {levels}VTOR={vtor:#010x} · "
        f"CFSR={cfsr:#x} · HFSR={hfsr:#x} · status={status}"
    )
    if vtor != CODE or cfsr or hfsr:
        raise ConfigError(f"unexpected vector table or CPU fault: {summary}")
    # The external bank and TLSF initialize before the BSP owns the UART.
    setup = {7: "TLSF heap setup failed", 8: "PSRAM setup failed", 9: "MPU setup failed"}
    if status in setup and "SF32LB57-LCD START" not in lines:
        raise ConfigError(f"{setup[status]}: {summary}")
    if outcome not in ("SF32LB57-LCD PASS", "SF32LB57-LCD FAIL"):
        raise ConfigError(f"SF32LB57-LCD timed out after {timeout} s, check --timeout and UART: {summary}")
    if outcome == "SF32LB57-LCD FAIL" or status:
        reasons = {
            1: "application failure",
            2: "ROM UART handoff failed",
        }
        # Only blink_runner owns I2C1 and assigns these status codes.
        # Other apps can return any sf_err_t, including SF_ERR_IO (5).
        if counters:
            reasons.update(
                {
                    3: "I2C1 not ready",
                    4: "AW9523 probe failed",
                    5: "AW9523 restore failed",
                }
            )
        reason = reasons.get(status, "application failure" if status else "board failure")
        raise ConfigError(f"{reason}: {summary}")
    if lines[:1] != ["SF32LB57-LCD START"] or (counters and lines[1:2] != ["AW9523 ID=23"]):
        raise ConfigError(f"missing SF32LB57-LCD startup or expander identification: {summary}")
    print(summary)
    return lines, elapsed


def run_ram(
    product: Path,
    folder: Path,
    port: str,
    timeout: int,
    toolchain: str = "gcc",
    *,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    payload, addresses, image, layout = _image(
        product, folder, preset=preset, target=target, mode=mode
    )
    with connect(port) as link, link.ram_session():
        link.launch(payload, layout)
        probe = UartDmaProbe(link.uart) if "dma_probe" in image["components"] else None
        lines, elapsed = _observe(
            link, addresses, timeout, on_line=probe.on_line if probe else None
        )
        if probe:
            probe.verify(lines)
        if "coremark" in image["instances"]:
            verify_dll1(link)
            check_result(image, lines, elapsed, toolchain)
