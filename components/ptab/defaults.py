# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Implicit PTAB v3 storage, RAM and SiP windows from SiFli-SDK tools/build/ptab.py."""

from .address import canonical_region, get_region_memory_type, parse_size, resolve_region_address

NAND_BLOCK_SIZE_DEFAULT = 128 * 1024
NAND_BLOCK_SIZE_CHOICES = (NAND_BLOCK_SIZE_DEFAULT, 256 * 1024)


def _partition(name, kind, region, offset, size, **attributes):
    return dict(name=name, type=kind, region=region, offset=offset, size=size, **attributes)


def _ram(name, region, offset, size, **attributes):
    return _partition(name, "data", region, offset, size, subtype="ram", **attributes)


def _raw(name, region, offset, size):
    return _partition(name, "data", region, offset, size, subtype="raw", aliases=[name.upper()])


def _bootloader(region, offset, size, execution, destination):
    return _partition(
        "bootloader",
        "bootloader",
        region,
        offset,
        size,
        core="HCPU",
        exec={"region": execution, "offset": destination},
    )


def _sip_windows(parts, config):
    """Let each SiP data window start after its last reserved execution byte."""
    sizes = {
        region: device["size"]
        for region, device in config["memory_info"].items()
        if device["sip"] and device["type"] == "psram" and device["size"] > 0
    }
    if not sizes:
        return
    names = set()
    ends = dict.fromkeys(sizes, 0)
    for part in parts:
        names.add(part["name"].lower())
        names.update(alias.lower() for alias in part.get("aliases", []))
        if "exec" in part:
            target = part["exec"]
            region = canonical_region(target["region"].lower())
            size = parse_size(part["size"])
            if region in ends and size > 0:
                end = parse_size(target["offset"]) + size
                ends[region] = max(ends[region], end)

    # One device is always psram_data. For two devices, prefer MPI1 and MPI2.
    regions = sorted(sizes, key=lambda item: (len(item), item))
    if len(regions) > 1 and "mpi2" in regions:
        regions.remove("mpi2")
        regions.insert(1, "mpi2")
    for region, name in zip(regions, ("psram_data", "psram_data2")):
        if name in names:
            continue
        total, offset = sizes[region], ends[region]
        if offset > total:
            raise ValueError(
                f"PSRAM exec reservation overflow: {region} reserved {offset} bytes > total {total} bytes"
            )
        if offset < total:
            yield _ram(name, region, offset, total - offset)


def _boot_region(parts, config):
    for match in (
        {"name": "bootloader"},
        {"name": "flash_table"},
        {"type": "app", "subtype": "factory", "core": "hcpu"},
        {"type": "app", "core": "hcpu"},
        {"type": "app", "subtype": "factory"},
        {"type": "app"},
    ):
        for part in parts:
            if all(part.get(key, "").lower() == value for key, value in match.items()):
                region = part["region"]
                kind = get_region_memory_type(region, config)
                if kind in {"nor", "nand", "sd"}:
                    return region, kind
                break
    return None, None


def storage_defaults(region, kind, config):
    """Share the SF32LB52 and SF32LB57 boot media layouts with the validator."""
    series = config["series"]
    if kind == "sd":
        yield _raw("mbr", region, 0, 0x1000)
        yield _partition("flash_table", "ftab", region, 0x1000, 0x8000)
        yield _bootloader(region, 0x61000, 0x10000, "hpsys_ram", 0x20000)
        yield _raw("factory_data", region, 0x41000, 0x20000)
    elif kind == "nand":
        block = config["memory_info"][region].get("block_size", NAND_BLOCK_SIZE_DEFAULT)
        if block not in NAND_BLOCK_SIZE_CHOICES:
            # Validation reports the invalid block size after materialization.
            block = NAND_BLOCK_SIZE_DEFAULT
        # SF32LB57 can boot from MPI2 or MPI3. The MAC follows the boot SBUS.
        mac = 0x62000000 if series == "sf32lb52" else resolve_region_address(region, 0, config)[0]
        yield _partition(
            "flash_table", "ftab", region, 0, 0x8000, attrs={"AUTO_FLASH_MAC_ADDRESS": mac}
        )
        yield _raw("factory_data", region, 2 * block, block)
        yield _bootloader(region, 4 * block, 0x10000, "hpsys_ram", 0x20000)
    elif kind == "nor":
        yield _partition("flash_table", "ftab", region, 0, 0x8000)
        yield _bootloader(region, 0x10000, 0x10000, "hpsys_ram", 0x20000)


def _boot_layout(parts, config):
    series = config["series"]
    if series in {"sf32lb56", "sf32lb58"}:
        table_size = 0x8000 if series == "sf32lb56" else 0x5000
        data_offset = 0x20000 if series == "sf32lb56" else 0
        yield _partition("flash_table", "ftab", "mpi5", 0, table_size)
        yield _bootloader("mpi5", 0x20000, 0x20000, "mpi5", 0x20000)
        yield _ram("bootloader_ram_data", "hpsys_ram", data_offset, 0x10000, core="HCPU")
        return
    if series not in {"sf32lb52", "sf32lb57"}:
        return

    region, kind = _boot_region(parts, config)
    yield from storage_defaults(region, kind, config)
    size = 0x7FC00 if series == "sf32lb52" else 0x6FC00
    yield _ram("hcpu_ram_data", "hpsys_ram", 0, size)
    yield _ram("bootloader_ram_data", "hpsys_ram", 0x40000, 0x10000, core="HCPU")
    if series == "sf32lb52":
        yield _ram("lpsys_ram", "lpsys_ram", 0, 0x6000)


def with_defaults(parts, config):
    """Explicit names take precedence over defaults, including boot RAM windows."""
    names = {part["name"].lower() for part in parts}
    return [
        *parts,
        *_sip_windows(parts, config),
        *(part for part in _boot_layout(parts, config) if part["name"] not in names),
    ]
