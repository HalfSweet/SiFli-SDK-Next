# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Resolve the three views of a v3 partition: download, ROM copy and CPU execution."""

from . import model


def select_exec_addr(mem_type, sbus, cbus, core=None):
    """ACPU fetches through SBUS, even when another core sees an XIP alias."""
    return sbus if (core or "").upper() == "ACPU" or mem_type in {"ram", "nand"} else cbus


def _memory_type(region, config):
    if region.startswith("psram"):
        return "psram"
    return model.get_region_memory_type(region, config) or "nor"


def resolve_partition(part, chip_config):
    """Use the ROM's bus for copy destinations and the target's bus for PC/VTOR."""
    region = part["region"]
    core = part.get("core", "HCPU").upper()
    offset, size = model.parse_size(part["offset"]), model.parse_size(part["size"])
    kind = _memory_type(region, chip_config)
    sbus, cbus = model.resolve_region_address(region, offset, chip_config, core)
    download = cbus if kind == "nor" else sbus
    result = {
        **part,
        "offset": offset,
        "size": size,
        "memory_type": kind,
        "address": download,
        "start_addr": sbus if core == "ACPU" or part.get("subtype") == "ram" else download,
    }
    if "exec" in part:
        dest = part["exec"]
        region = dest["region"]
        offset = model.parse_size(dest["offset"])
        result["exec"] = {"region": region, "offset": offset}
        kind = _memory_type(region, chip_config)
        sbus, cbus = model.resolve_region_address(region, offset, chip_config, core)
        # ACPU RAM on the 58 series has a local, zero-based alias. BL2 writes
        # through the HCPU window even though the image links at the local base.
        copy_to = sbus
        if core == "ACPU" and kind == "ram":
            copy_to, _ = model.resolve_region_address(region, offset, chip_config, "HCPU")
    else:
        # Both ROM addresses must agree for in-place NOR, including ACPU.
        copy_to = select_exec_addr(kind, sbus, cbus)

    result["exec_type"] = kind
    result["exec_addr"] = select_exec_addr(kind, sbus, cbus, core)
    if part["type"] in {"app", "bootloader"}:
        result["xip_base"] = copy_to
    if part["type"] == "bootloader":
        # ROM reserves at least the chip's FLASH_BOOT_LOADER_SIZE in SRAM.
        minimum = {
            "sf32lb52": 0x20000,
            "sf32lb56": 0x20000,
            "sf32lb57": 0x10000,
            "sf32lb58": 0x20000,
        }
        result["exec_size"] = max(size, minimum.get(chip_config.get("series"), 0))
    index = model.get_acpu_code_rom_index(part)
    if index is not None:
        result["rom_index"] = index
    return result


def resolve_ptab(ptab):
    """Preserve declaration order for implicit FTAB slots and FAL exports."""
    config = ptab.get_chip_config()
    parts = {}
    for part in ptab.partitions:
        name = part["name"]
        if name in parts:
            raise ValueError(f"ptab: duplicate partition {name}")
        parts[name] = resolve_partition(part, config)
    return {
        "version": 3,
        "chip": ptab.chip,
        "series": ptab.chip_series,
        "memory": ptab.memory,
        "order": list(parts),
        "partitions": parts,
    }
