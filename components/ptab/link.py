# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 linker windows and ELF selectors from SiFli-SDK tools/build/gen_link_lds.py."""

from . import model
from .resolve import resolve_ptab, select_exec_addr

__all__ = ["compute_link_defines", "select_exec_addr"]

_RESERVED = {"ROM", "RAM", "ROM_EX", "PSRAM", "PSRAM2", "ROM2", "ROM3", "DTCM"}


def _selectors(items):
    return {
        "selectors": items,
        "selectors_gnu": [f"*{s.get('object', '')}({s['section']})" for s in items],
        "selectors_keil": [f"{s.get('object', '*')}.o ({s['section']})" for s in items],
    }


def _window(part, fallback=(0, 0)):
    return (part["start_addr"], part["size"]) if part else fallback


def _hcpu_windows(config, named):
    """56 and 58 reserve read-only data and a mailbox at the end of HCPU SRAM."""
    series = config["series"]
    ro = {"sf32lb56": 0x4000, "sf32lb58": 0x4C00}.get(series, 0)
    if "hcpu_ram_data" in named:
        data = _window(named["hcpu_ram_data"])
    else:
        banks = config["ram"]["hpsys"]["ram"].values()
        base = min(bank["hcpu"]["offset"] for bank in banks)
        size = sum(bank["hcpu"]["size"] for bank in banks)
        # ACPU owns the SF32LB58 banks above the two MiB HCPU address window.
        if series == "sf32lb58":
            size = min(size, 0x200000)
        mailbox = 0x800 if series == "sf32lb58" else 0x400
        data = (base, size - ro - mailbox)
    base, size = data
    return data, _window(named.get("hcpu_ro_data"), (base + size, ro))


def _lcpu_windows(config):
    """Default controller RAM image. The last KiB is reserved for the mailbox."""
    system = config["ram"].get("lpsys", {})
    series = config["series"]
    if series in {"sf32lb56", "sf32lb58"}:
        # The executable view starts at ITCM and the data view starts at DTCM.
        code_size, capacity = (0xF000, 0x18000) if series == "sf32lb56" else (0x3E800, 0xE0000)
        code = system["itcm"]["lcpu"]["offset"]
        data = system["dtcm"]["lcpu"]["offset"]
    else:
        # The 52-series database omits the controller's fixed ROM extension window.
        bank = system.get("ram", {}).get("ram0", {}).get("lcpu", {})
        code, code_size = bank.get("code_offset", 0x00400000), 0x3000
        data, capacity = bank.get("offset", 0x20400000), bank.get("size", 0x6000)
    return (code, code_size), (data, capacity - 0x400)


def _code(parts, name, core):
    """A FlashDB database may share the image role's name, such as dfu."""
    role = {"main": "factory", "dfu": "dfu"}.get(name)
    for part in parts.values():
        if part.get("core", "HCPU").upper() != core:
            continue
        if name == "bootloader" and part["type"] == "bootloader":
            return part
        if part["type"] != "app":
            continue
        if role:
            if part.get("subtype") == role and "rom_index" not in part:
                return part
        elif part["name"] == name:
            return part
    return None


def _images(ptab, parts, core):
    extra = []
    if core == "ACPU":
        for item in model.iter_acpu_code_ext_partitions_v3(ptab):
            index = item["rom_index"]
            extra.append(
                {
                    "index": index,
                    "memory": f"ACPU_ROM{index}",
                    "image": item["image"],
                    "section": item["section"],
                    "base": parts[item["name"]]["exec_addr"],
                    "size": item["size"],
                    **_selectors(item["selectors"]),
                }
            )
    resources = []
    for p in model.iter_int_res_partitions_v3(ptab, core):
        part = parts[p["name"]]
        if part["name"].upper() in _RESERVED:
            raise ValueError(f"ptab: {part['name']} conflicts with a reserved linker region")
        resources.append(
            {
                "name": part["name"],
                "name_upper": part["name"].upper(),
                "base": part["address"],
                "size": part["size"],
                **_selectors(model.get_partition_selectors_v3(part)),
            }
        )
    return {"ACPU_EXT_CODE_REGIONS": extra, "INT_RES_PARTS": resources}


def compute_link_defines(ptab, name, core):
    """Resolve per-image windows, including controller defaults and non-contiguous sections."""
    parts = resolve_ptab(ptab)["partitions"]
    named = dict(parts)
    for part in parts.values():
        for alias in part.get("aliases", []):
            named[alias.lower()] = part
    config = ptab.get_chip_config()
    name, core = name.lower(), core.upper()
    hp_ram, hp_ro = _hcpu_windows(config, named)
    code = _code(parts, name, core)
    if core == "LCPU" and code is None and name in {"main", "lcpu"}:
        rom, ram = _lcpu_windows(config)
    else:
        if not code or (name == "bootloader" and "exec" not in code):
            raise ValueError(f"ptab: missing {core} execution window for {name}")
        rom = code["exec_addr"], code.get("exec_size", code["size"])
        if name == "bootloader":
            ram = _window(named.get("bootloader_ram_data") or named.get("bootloader_ram"), hp_ram)
        elif core == "ACPU":
            ram = _window(named.get("acpu_ram_data"), rom if "exec" in code else hp_ram)
        elif core == "LCPU":
            ram = _window(
                named.get("lcpu_ram_data") or named.get("lpsys_ram"), _lcpu_windows(config)[1]
            )
        else:
            ram = hp_ram

    psram = named.get("psram_data")
    second = named.get("psram_data2")
    if second and (
        not psram
        or (
            model.canonical_region(psram["region"]) == "mpi2"
            and model.canonical_region(second["region"]) == "mpi1"
        )
    ):
        psram, second = second, psram
    windows = {
        "ROM": rom,
        "RAM": ram,
        "ROM_EX": hp_ro if core == "HCPU" else (0, 0),
        "PSRAM": _window(psram),
        "PSRAM2": _window(second),
    }
    for role, key in (("ROM2", "hcpu_flash2_img"), ("ROM3", "hcpu_flash2_font")):
        if key in named:
            windows[role] = _window(named[key])
    defines = _images(ptab, parts, core)
    for role, (base, size) in windows.items():
        defines[f"__{role}_BASE"] = base
        defines[f"__{role}_SIZE"] = size
    return defines
