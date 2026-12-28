# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Program the uploaded sftool_param.json over UART while the console is closed."""

from __future__ import annotations

import os
import platform
import re
import shutil
import subprocess
import tempfile
from typing import List
from typing import Optional
from typing import Tuple

from sdk_test.errors import FirmwareError
from sdk_test.firmware import portable
from sdk_test.firmware import read_sftool_param
from sdk_test.platforms import REPOSITORY_ROOT
from sdk_test.platforms import jlink_device

from ..errors import TransportError

#: Default download baud. The SDK's flash_ext.py uses 1 Mbaud.
DEFAULT_BAUD = 1000000


def normalize_uart_port(port: str) -> str:
    """Accept ``13``, ``com13``, or ``\\\\.\\COM13`` for ``COM13`` on Windows."""
    cleaned = port.strip()
    if platform.system() != "Windows":
        return cleaned
    if cleaned.startswith("\\\\.\\"):
        tail = cleaned[4:]
        if tail.upper().startswith("COM"):
            return tail.upper()
    upper = cleaned.upper()
    if not upper.startswith("COM") and cleaned.isdigit():
        return f"COM{cleaned}"
    if cleaned != upper and upper.startswith("COM"):
        return upper
    return cleaned


def uart_port_key(port: str) -> str:
    """Canonical comparison key across Windows ``\\\\.\\COMx`` and macOS ``/dev/tty.*`` aliases."""
    normalized = normalize_uart_port(port)
    if normalized.startswith("\\\\.\\") and normalized[4:].upper().startswith("COM"):
        normalized = normalized[4:]
    elif normalized.startswith("/dev/tty."):
        normalized = "/dev/cu." + normalized[len("/dev/tty.") :]
    return normalized.casefold()


def build_flash_arguments(build_dir: str, config: dict) -> List[str]:
    """Turn ``sftool_param.json`` into ``sftool write_flash`` file arguments.

    Relative image paths are resolved against the directory being flashed, which
    is what the generator means by them -- the build directory when a bench is
    flashed in place, the unpacked package when one was uploaded.
    """
    files = (config.get("write_flash") or {}).get("files") or []
    if not isinstance(files, list):
        raise FirmwareError("sftool_param.json: write_flash.files must be a list")

    arguments: List[str] = []
    for entry in files:
        if not isinstance(entry, dict):
            continue
        path = entry.get("path")
        if not path:
            continue
        path = portable(str(path))
        if not os.path.isabs(path):
            path = os.path.join(build_dir, path)
        if not os.path.isfile(path):
            raise FirmwareError(f"Flash image not found: {path}")
        address = entry.get("address")
        arguments.append(f"{path}@{address}" if address else path)

    if not arguments:
        raise FirmwareError("sftool_param.json lists no flashable images")
    return arguments


def infer_chip_from_platform(platform_name: Optional[str]) -> Optional[str]:
    """Infer ``SF32LB5x`` chip family identifier from a board platform string."""
    if not platform_name:
        return None
    match = re.search(r"lb(5[25678])", str(platform_name).lower())
    if match:
        return f"SF32LB{match.group(1)}"
    return None


def _parse_verify_flag(value: object, source: str) -> bool:
    """Validate a boolean ``verify`` option from config or ``sftool_param.json``."""
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        normalized = value.strip().lower()
        if normalized == "true":
            return True
        if normalized == "false":
            return False
    raise TransportError(f"{source} must be a boolean (true/false), got {value!r}")


def _infer_board_target(
    platform_name: Optional[str], sdk_root: Optional[str] = None
) -> Tuple[Optional[str], Optional[str]]:
    """Read ``(chip, memory)`` from the board's ``JLINK_DEVICE`` when available."""
    if not platform_name:
        return None, None
    root = sdk_root or REPOSITORY_ROOT
    device = jlink_device(platform_name, root)
    if not device:
        return None, None
    parts = device.strip().upper().split("_")
    head_match = re.match(r"^(SF32LB5[25678])X?$", parts[0])
    if not head_match:
        return None, None
    chip_name = head_match.group(1)
    mem_name = "_".join(parts[1:]).lower() if len(parts) > 1 else None
    return chip_name, mem_name


def _default_flash_base(chip: str, memory: str) -> str:
    """Return the canonical flash controller base address for ``(chip, memory)``."""
    chip_upper = chip.upper()
    is_high_space = memory.startswith(("nand", "sd", "emmc"))
    if is_high_space:
        if chip_upper.startswith("SF32LB58"):
            return "0x68000000"
        if chip_upper.startswith("SF32LB55") and memory.startswith(("sd", "emmc")):
            return "0x68000000"
        if chip_upper.startswith(("SF32LB55", "SF32LB56", "SF32LB57")):
            return "0x64000000"
        return "0x62000000"
    if chip_upper.startswith("SF32LB58"):
        return "0x18000000"
    if chip_upper.startswith("SF32LB56"):
        return "0x14000000"
    if chip_upper.startswith("SF32LB55"):
        return "0x10000000"
    return "0x12000000"


def resolve_sftool_target(
    build_dir: Optional[str] = None,
    *,
    chip: Optional[str] = None,
    memory: Optional[str] = None,
    address: Optional[str] = None,
    platform_name: Optional[str] = None,
    sdk_root: Optional[str] = None,
) -> Tuple[str, str, str]:
    """Resolve ``(chip, memory, probe_address)`` for an ``sftool`` reset probe.

    The 4-byte ``read_flash`` probe address is derived strictly from an explicit
    ``reset.address`` override, the ``base`` of the firmware package, or the chip/memory
    family base map -- never from arbitrary partition offsets in ``write_flash.files``.
    """
    param_chip: Optional[str] = None
    param_mem: Optional[str] = None
    param_base: Optional[str] = None

    if (
        not (chip and memory and address)
        and build_dir
        and os.path.isfile(os.path.join(build_dir, "sftool_param.json"))
    ):
        config = read_sftool_param(build_dir)
        if config.get("chip"):
            param_chip = str(config["chip"])
        if config.get("memory"):
            param_mem = str(config["memory"]).lower()
        if config.get("base"):
            param_base = str(config["base"])

    board_chip, board_mem = (
        _infer_board_target(platform_name, sdk_root)
        if (not chip or not memory)
        else (None, None)
    )

    raw_chip = (
        chip or param_chip or board_chip or infer_chip_from_platform(platform_name)
    )
    if not raw_chip:
        raise TransportError(
            "sftool reset needs a chip name (e.g. SF32LB52); set `reset.chip` "
            "in the runner config or upload a firmware package with sftool_param.json"
        )
    resolved_chip = infer_chip_from_platform(str(raw_chip)) or str(raw_chip).strip()

    resolved_mem = str(memory or param_mem or board_mem or "nor").lower()
    if address or param_base:
        resolved_addr = str(address or param_base)
    else:
        resolved_addr = _default_flash_base(str(resolved_chip), resolved_mem)

    return str(resolved_chip), resolved_mem, resolved_addr


def check_target_chip(port: str, build_dir: str) -> None:
    """Apply the same chip check as direct programming. Other chips have no serial identity."""
    from tools.config import ConfigError
    from tools.flash import check_target
    from tools.serial57 import SERIES

    config = read_sftool_param(build_dir)
    chip = config.get("chip")
    if chip not in SERIES.values():
        return
    try:
        check_target(port, chip, int(config["base"], 0) if "base" in config else None)
    except (ConfigError, OSError) as exc:
        raise TransportError(f"{chip} preflight failed: {exc}") from exc


class SftoolTransport:
    """Flashes a board through its UART download mode."""

    def __init__(
        self,
        port: str,
        baud: int = DEFAULT_BAUD,
        sftool: Optional[str] = None,
        timeout: float = 300.0,
    ) -> None:
        self.port = normalize_uart_port(port)
        self.baud = baud
        self.timeout = timeout
        raw_sftool = sftool or shutil.which("sftool")
        if raw_sftool and (
            os.sep in raw_sftool or (os.altsep is not None and os.altsep in raw_sftool)
        ):
            raw_sftool = os.path.abspath(raw_sftool)
        self._sftool = raw_sftool

    @property
    def sftool(self) -> str:
        if not self._sftool:
            raise TransportError(
                "Cannot find the `sftool` command. It is installed with the SDK "
                "python environment; run export.ps1/export.sh first."
            )
        return self._sftool

    def flash(self, build_dir: str, verify: Optional[bool] = None) -> str:
        """Program every image named in the build's ``sftool_param.json``."""
        build_dir = os.path.abspath(build_dir)
        config = read_sftool_param(build_dir)
        chip = config.get("chip")
        memory = str(config.get("memory", "NOR")).lower()
        if not chip:
            raise TransportError("sftool_param.json has no `chip` field")

        write_flash = config.get("write_flash") or {}
        if not isinstance(write_flash, dict):
            raise FirmwareError("sftool_param.json: write_flash must be an object")

        if verify is None:
            raw_verify = write_flash.get("verify", False)
            do_verify = (
                False
                if raw_verify is None
                else _parse_verify_flag(
                    raw_verify, "sftool_param.json write_flash.verify"
                )
            )
        else:
            do_verify = _parse_verify_flag(verify, "flash.verify")

        write_cmd = ["write_flash"]
        if do_verify:
            write_cmd.append("--verify")

        command = [
            self.sftool,
            "-p",
            self.port,
            "-b",
            str(self.baud),
            "-c",
            str(chip),
            "-m",
            memory,
        ] + write_cmd + build_flash_arguments(build_dir, config)

        return self._run(command, cwd=build_dir, timeout=self.timeout)

    def reset(
        self,
        *,
        build_dir: Optional[str] = None,
        chip: Optional[str] = None,
        memory: Optional[str] = None,
        address: Optional[str] = None,
        platform_name: Optional[str] = None,
        sdk_root: Optional[str] = None,
        timeout: float = 30.0,
    ) -> str:
        """Reset a UART-only board via ``sftool`` hardware reset + soft_reset."""
        resolved_chip, resolved_mem, resolved_addr = resolve_sftool_target(
            build_dir,
            chip=chip,
            memory=memory,
            address=address,
            platform_name=platform_name,
            sdk_root=sdk_root,
        )
        with tempfile.TemporaryDirectory(prefix="sftool_rst_") as tmp_dir:
            probe_path = os.path.join(tmp_dir, "probe.bin")
            command = [
                self.sftool,
                "-p",
                self.port,
                "-b",
                str(self.baud),
                "-c",
                resolved_chip,
                "-m",
                resolved_mem,
                "--before",
                "default_reset",
                "--after",
                "soft_reset",
                "read_flash",
                f"{probe_path}@{resolved_addr}:4",
            ]
            return self._run(command, cwd=tmp_dir, timeout=timeout)

    def _run(self, command: List[str], *, cwd: str, timeout: float) -> str:
        try:
            completed = subprocess.run(
                command,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=timeout,
                cwd=cwd,
                check=False,
            )
        except FileNotFoundError as exc:
            raise TransportError(f"sftool not found: {self._sftool}") from exc
        except subprocess.TimeoutExpired as exc:
            raise TransportError(
                f"sftool timed out after {timeout:.0f}s on {self.port}"
            ) from exc

        output = (completed.stdout or "") + (completed.stderr or "")
        if completed.returncode != 0:
            raise TransportError(
                f"sftool failed (exit {completed.returncode}):\n{output.strip()}"
            )
        return output
