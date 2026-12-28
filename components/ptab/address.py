# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 size, address and memory rules from SiFli-SDK tools/build/ptab.py."""

import copy
import re
from functools import cache

_SIZE_UNITS = {"k": 1 << 10, "m": 1 << 20, "g": 1 << 30}


def parse_size(value: int | str) -> int:
    """Convert integer, hexadecimal, or K/KB, M/MB and G/GB values to bytes."""
    if type(value) is int:
        return value
    if not isinstance(value, str):
        raise TypeError(f"Invalid size: {value!r}")
    value = value.strip()
    if not value:
        return 0
    if value.lower().startswith("0x"):
        return int(value, 16)
    match = re.fullmatch(r"(\d+)\s*([a-zA-Z]+)", value)
    if match:
        unit = match[2].lower().removesuffix("b")
        if unit not in _SIZE_UNITS:
            raise ValueError(f"Unknown size unit: {match[2]}")
        return int(match[1]) * _SIZE_UNITS[unit]
    return int(value)


def chip_series(chip: str) -> str | None:
    """Find the SiliconSchema series for a family, part number or SiP variant."""
    match = re.match(r"SF32LB\d{2}", chip, re.IGNORECASE)
    if match:
        return match[0].lower()
    if chip.upper().startswith("SF32BPRT"):
        return "sf32lb57"
    return None


@cache
def _database(model):
    # A product build supplies its existing SiliconSchema with tracked inputs.
    # Standalone PTAB readers share the same validated model and errata.
    from components.silicon_schema.model import SiliconSchema

    return SiliconSchema(model)


def load_chip_config(chip_series: str, *, silicon=None) -> dict:
    """Materialize the bus windows independently of an installed memory device."""
    silicon = silicon or _database(chip_series.upper() + "x")
    if silicon.series != chip_series:
        raise ValueError(f"ptab chip series {chip_series} differs from board {silicon.series}")
    return {
        "series": chip_series,
        "mpi": copy.deepcopy(silicon.mpi),
        "ram": copy.deepcopy(silicon.ram),
        "sdmmc": copy.deepcopy(silicon.sdmmc),
    }


def memory_region(memory: dict) -> str:
    region = memory.get("mpi") or memory.get("sdmmc") or memory.get("name") or ""
    region = region.strip()
    return region if region.startswith(("mpi", "sdmmc")) else ""


def memory_config(chip: str, memory: list[dict], *, silicon=None) -> dict:
    """Combine exact SiP part data with explicit MPI or SDMMC device declarations."""
    series = chip_series(chip)
    if not series:
        raise ValueError(f"ptab: unknown chip {chip!r}")
    if silicon is None:
        silicon = _database(series.upper() + "x")
        if series == "sf32lb52" and chip.upper() not in silicon.variants:
            silicon = _database("SF32LB52_X")
    config = load_chip_config(series, silicon=silicon)
    variant = silicon.variants.get(chip.upper(), {})
    installed = {
        item["mpi"]: {"type": item["type"], "size": item["size"], "sip": True}
        for item in variant.get("memory", [])
        if item.get("mpi")
    }
    for item in memory:
        region = memory_region(item)
        if not region:
            raise ValueError("ptab memory: expected mpi or sdmmc device")
        device = {
            "type": item.get("type", "unknown"),
            "size": parse_size(item.get("size", 0)),
            "sip": False,
        }
        if "block_size" in item:
            try:
                device["block_size"] = parse_size(item["block_size"])
            except (ValueError, TypeError):
                # Retain invalid values for the validator's device-specific diagnostic.
                device["block_size"] = item["block_size"]
            device["block_size_explicit"] = True
        installed[region] = device
    config["memory_info"] = installed
    return config


def convert_to_cbus_addr(addr: int, offset: int, core=None, *, series: str) -> tuple[int, int]:
    """Translate the local instruction view, including SF32LB58's zero-based ACPU RAM."""
    core = (core or "hcpu").lower()
    series = series.lower()
    if series == "sf32lb55":
        return addr, offset
    if series not in {"sf32lb52", "sf32lb56", "sf32lb57", "sf32lb58"}:
        raise ValueError(f"Unknown chip: {series}")
    if core == "hcpu" and 0x60000000 <= addr < 0x70000000:
        return addr - 0x50000000, offset
    if core == "acpu":
        if series == "sf32lb58" and 0x20200000 <= addr < 0x20280000:
            return addr - 0x20200000, offset - 0x00200000
        if series == "sf32lb57" and 0x10000000 <= addr < 0x20000000:
            return addr + 0x50000000, offset
    return addr, offset


def canonical_region(region: str) -> str:
    """PSRAM execution aliases name the same physical MPI device."""
    match = re.fullmatch(r"psram(\d*)", region)
    return f"mpi{match[1] or '1'}" if match else region


def get_region_memory_type(region: str, chip_config: dict) -> str:
    if region.startswith(("hpsys", "lpsys")):
        return "ram"
    info = chip_config.get("memory_info", {}).get(canonical_region(region), {})
    default = "sd" if region.startswith("sdmmc") else ""
    return str(info.get("type", default)).strip().lower()


def resolve_region_address(
    region: str, offset: int, chip_config: dict, core=None
) -> tuple[int, int]:
    """Return (SBUS, CBUS) addresses for a byte offset in the requested core's view."""
    series = chip_config.get("series")
    region = canonical_region(region)
    if region in chip_config.get("mpi", {}):
        mpi = chip_config["mpi"][region]
        base = mpi["base"]["offset"]
        xip = (mpi.get("xip") or {}).get("offset", base)
        # SF32LB56 MPI2 has distinct windows for FLASH2 and PSRAM2.
        if (
            series == "sf32lb56"
            and region == "mpi2"
            and get_region_memory_type(region, chip_config) == "psram"
        ):
            base, xip = 0x60800000, 0x10800000
        return base + offset, xip + offset
    if region in chip_config.get("sdmmc", {}):
        address = chip_config["sdmmc"][region]["base"] + offset
        return address, address
    for system, fallback in (("hpsys", 0x20000000), ("lpsys", 0x20400000)):
        if region.startswith(system):
            banks = chip_config.get("ram", {}).get(system, {}).get("ram", {})
            base = next(
                (
                    bank[key]["offset"]
                    for key in ((core or "hcpu").lower(), "hcpu")
                    for bank in banks.values()
                    if key in bank and "offset" in bank[key]
                ),
                fallback,
            )
            address = base + offset
            cbus = (
                convert_to_cbus_addr(address, offset, core, series=series)[0] if series else address
            )
            return address, cbus
    raise ValueError(f"ptab: unknown address region {region!r}")


def get_download_addr_v3(region: str, offset: int, chip_config: dict, core=None) -> int:
    """NOR downloads use the XIP view. Other devices use the system bus."""
    sbus, cbus = resolve_region_address(region, offset, chip_config, core)
    return cbus if get_region_memory_type(region, chip_config) == "nor" else sbus
