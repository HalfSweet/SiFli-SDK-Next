# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 C macros and FAL entries adapted from SiFli-SDK tools/build/sdk_resource.py."""

import re

_HAL_TYPES = {
    "nor": "HAL_MEM_TYPE_NOR_FLASH",
    "nand": "HAL_MEM_TYPE_NAND_FLASH",
    "sd": "HAL_MEM_TYPE_SDMMC_STORAGE",
    "sdmmc": "HAL_MEM_TYPE_SDMMC_STORAGE",
    "emmc": "HAL_MEM_TYPE_SDMMC_STORAGE",
    "psram": "HAL_MEM_TYPE_PSRAM",
}


def is_fal_partition(part: dict) -> bool:
    """FAL exposes applications, filesystems and FlashDB databases."""
    if part.get("type") == "app":
        return part.get("subtype") != "ex"
    return part.get("type") == "data" and part.get("subtype") in ("filesystem", "flashdb_kv")


def fal_device(region: str) -> str | None:
    """Return the FAL device macro for a supported storage interface."""
    region = region.strip().lower()
    if re.fullmatch(r"mpi[1-5]", region):
        return f"NOR_FLASH{region[-1]}_DEV_NAME"
    if region in ("sdmmc1", "sdmmc2"):
        return f"{region.upper()}_DEV_NAME"
    return None


def _fal_entry(part):
    device = fal_device(part["region"])
    if not device:
        raise ValueError(f"{part['name']}: unsupported FAL region {part['region']}")
    return (
        f'    {{FAL_PART_MAGIC_WORD, "{part["name"]}", {device}, '
        f"0x{part['offset']:08X}, 0x{part['size']:08X}, 0}}"
    )


def _window(macros, prefix, start, size, offset, memory_type=None):
    macros[f"{prefix}_START_ADDR"] = start
    macros[f"{prefix}_SIZE"] = size
    macros[f"{prefix}_OFFSET"] = offset
    if memory_type in _HAL_TYPES or prefix in ("FLASH_BOOT_LOADER_EXEC", "HCPU_FLASH_CODE_EXEC"):
        macros[f"{prefix}_MEM_TYPE"] = _HAL_TYPES.get(memory_type)


def _storage(macros, part):
    name = part["name"].upper()
    names = [name, *(alias.strip().upper() for alias in part.get("aliases", []))]
    if part["type"] == "bootloader":
        names.append("FLASH_BOOT_LOADER")
    elif part["type"] == "data":
        subtype = part.get("subtype")
        if subtype in ("littlefs", "fat", "fatfs", "flashdb", "filesystem"):
            names.append("FS_REGION")
        elif subtype == "flashdb_kv":
            names.append(f"KVDB_{name}_REGION")
    for prefix in names:
        _window(
            macros, prefix, part["start_addr"], part["size"], part["offset"], part["memory_type"]
        )
    for key, value in part.get("attrs", {}).items():
        if isinstance(value, int):
            macros[key] = value


def _acpu(macros, part):
    """The .rom<N> selector owns the image index. ACPU always fetches through SBUS."""
    if "exec" not in part and part["memory_type"] != "nor":
        return
    index = part.get("rom_index") or 1
    region = f"ACPU_CODE_REGION{index}"
    offset = part.get("exec", part)["offset"]
    for suffix in ("", "_SBUS"):
        prefix = f"{region}_EXEC{suffix}"
        _window(macros, prefix, part["exec_addr"], part["size"], offset)
        for field in ("START_ADDR", "SIZE", "OFFSET"):
            macros[f"{region}{suffix}_{field}"] = f"{prefix}_{field}"
    base = re.sub(r"0*[1-9]\d*$", "", part["name"].upper())
    alias = f"APP_{base}_CODE" + (str(index) if index != 1 else "")
    _window(macros, alias, f"{region}_EXEC_START_ADDR", part["size"], offset)


def render_resolved(partitions, name="main", core="HCPU") -> str:
    """Render a macro block from resolved partitions without reloading the chip database."""
    macros = {}
    regions = {}
    by_name = {}
    apps = {}
    boot = None
    for part in partitions:
        regions.setdefault(part["region"], []).append(part)
        by_name[part["name"].lower()] = part
        if part["type"] == "bootloader":
            boot = part
        elif part["type"] == "app":
            owner = (part.get("core") or "HCPU").upper()
            apps.setdefault((part.get("subtype"), owner), part)

    entries = []
    for group in regions.values():
        for part in group:
            _storage(macros, part)
            if is_fal_partition(part):
                entries.append(_fal_entry(part))

    for prefix, part in (
        ("FLASH_BOOT_LOADER_EXEC", boot),
        ("HCPU_FLASH_CODE_EXEC", apps.get(("factory", "HCPU"))),
    ):
        if part and "exec" in part:
            _window(
                macros,
                prefix,
                part["exec_addr"],
                part.get("exec_size", part["size"]),
                part["exec"]["offset"],
                part["exec_type"],
            )
    for part in partitions:
        if (
            part["type"] == "app"
            and part.get("subtype") == "factory"
            and (part.get("core") or "").upper() == "ACPU"
        ):
            _acpu(macros, part)

    images = {
        "main": apps.get(("factory", core.upper())),
        "dfu": apps.get(("dfu", core.upper())),
        "bootloader": boot,
    }
    image = images.get(name.lower(), by_name.get(name.lower()))
    if image:
        if image is boot and "exec" in boot:
            macros["CODE_START_ADDR"] = "FLASH_BOOT_LOADER_EXEC_START_ADDR"
            macros["CODE_SIZE"] = "FLASH_BOOT_LOADER_EXEC_SIZE"
        else:
            macros["CODE_START_ADDR"] = image["exec_addr"]
            macros["CODE_SIZE"] = image["size"]

    lines = []
    for key, value in macros.items():
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", key):
            raise ValueError(f"Invalid PTAB macro name {key!r}")
        lines.append(f"#undef {key}")
        if value is None:
            continue
        if isinstance(value, int):
            value = f"(0x{value & 0xFFFFFFFF:08X})"
        elif not value.startswith("HAL_MEM_TYPE_"):
            value = f"({value})"
        lines.append(f"#define {key} {value}")
    if entries:
        entries_block = ", \\\n".join(entries)
        lines.extend(
            [
                "#ifndef FAL_PART_TABLE",
                "#define FAL_PART_TABLE \\",
                "{ \\",
                entries_block + " \\",
                "}",
                "#endif",
            ]
        )
    return "\n".join(lines) + "\n"


def render(ptab_obj, name="main", core="HCPU") -> str:
    """Generate PTAB macros for a standalone v3 document."""
    from .resolve import resolve_partition

    config = ptab_obj.get_chip_config()
    resolved = [resolve_partition(part, config) for part in ptab_obj.partitions]
    return render_resolved(resolved, name, core)
