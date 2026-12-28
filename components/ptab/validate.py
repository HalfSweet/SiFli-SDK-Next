# Copyright (c) 2025 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Semantic PTAB v3 checks from SiFli-SDK tools/build/validate_ptab_v3.py."""

import re
from dataclasses import dataclass
from itertools import pairwise
from typing import Any

from . import model
from .address import memory_region
from .defaults import NAND_BLOCK_SIZE_CHOICES, NAND_BLOCK_SIZE_DEFAULT, storage_defaults
from .header import fal_device, is_fal_partition

# Extra ACPU images occupy slots .rom2 through .rom6.
_ACPU_CODE_ROM_INDEX_MAX = 6
_ACPU_CODE_NAME_SUFFIX_RE = re.compile(r"^(.*?)(\d+)$")


def get_acpu_code_name_suffix(name: str) -> int | None:
    """Return the trailing image index of an ACPU code partition name.

    Returns None when the name carries no suffix. The index must agree with the
    partition's image number (its '.rom<N>' section, or 1 for the first image).
    """
    match = _ACPU_CODE_NAME_SUFFIX_RE.match(str(name or "").strip())
    if not match or not match.group(1):
        return None
    index = int(match.group(2))
    return index if index >= 1 else None


@dataclass(frozen=True)
class ValidationError:
    message: str
    severity: str = "error"

    def __str__(self):
        return f"[{self.severity.upper()}] {self.message}"


def _nand_block_info(region: str, chip_config: dict) -> tuple[int, bool]:
    info = chip_config.get("memory_info", {}).get(region, {})
    try:
        block_size = model.parse_size(info.get("block_size", NAND_BLOCK_SIZE_DEFAULT))
    except (ValueError, TypeError):
        block_size = NAND_BLOCK_SIZE_DEFAULT
    return block_size, bool(info.get("block_size_explicit"))


def _partition_tags(partition: dict) -> set[str]:
    tags = [partition.get("name", ""), *partition.get("aliases", [])]
    return {tag.strip().upper() for tag in tags if tag}


def _validate_reserved_partition(partitions: list[dict], expected: dict) -> list[ValidationError]:
    region = expected["region"]
    tag = expected["name"].upper()
    layout = expected["offset"], expected["size"]
    description = f"offset=0x{layout[0]:X}, size=0x{layout[1]:X}"
    candidates = [p for p in partitions if p.get("region") == region and tag in _partition_tags(p)]
    if not candidates:
        return [
            ValidationError(
                f"SF32LB52 region '{region}' must define reserved partition '{tag}' as "
                f"type='data', subtype='raw' with {description}"
            )
        ]

    actual = []
    for partition in candidates:
        if partition.get("type") != "data" or partition.get("subtype") != "raw":
            continue
        try:
            offset = model.parse_size(partition.get("offset", 0))
            size = model.parse_size(partition.get("size", 0))
            if (offset, size) == layout:
                return []
            actual.append(f"{partition.get('name', '?')}: offset=0x{offset:X}, size=0x{size:X}")
        except (ValueError, TypeError):
            actual.append(f"{partition.get('name', '?')}: invalid offset/size")

    prefix = f"SF32LB52 reserved partition '{tag}' in region '{region}'"
    if not actual:
        names = ", ".join(p.get("name", "?") for p in candidates)
        return [ValidationError(f"{prefix} must use type='data', subtype='raw' (found: {names})")]
    return [
        ValidationError(
            f"{prefix} has invalid placement; expected {description}; found {', '.join(actual)}"
        )
    ]


def validate_nand_memory_block_sizes(ptab_obj) -> list[ValidationError]:
    errors: list[ValidationError] = []
    for idx, memory in enumerate(getattr(ptab_obj, "memory", []) or []):
        if not isinstance(memory, dict) or "block_size" not in memory:
            continue

        region = memory_region(memory) or f"memory[{idx}]"
        mem_type = str(memory.get("type") or "").strip().lower()
        if mem_type != "nand":
            errors.append(
                ValidationError(f"Memory '{region}': block_size is only supported for NAND memory")
            )
            continue

        try:
            block_size = model.parse_size(memory.get("block_size", 0))
        except (ValueError, TypeError) as e:
            errors.append(
                ValidationError(
                    f"Memory '{region}': invalid block_size value '{memory.get('block_size')}': {e}"
                )
            )
            continue

        if block_size not in NAND_BLOCK_SIZE_CHOICES:
            errors.append(
                ValidationError(f"Memory '{region}': NAND block_size must be 0x20000 or 0x40000")
            )

    return errors


def validate_nand_partition_alignment(
    partitions: list[dict], chip_config: dict
) -> list[ValidationError]:
    errors: list[ValidationError] = []
    for partition in partitions:
        region = str(partition.get("region") or "").strip()
        if not region or model.get_region_memory_type(region, chip_config) != "nand":
            continue

        block_size, explicit = _nand_block_info(region, chip_config)
        if not explicit:
            continue
        if block_size not in NAND_BLOCK_SIZE_CHOICES:
            continue

        try:
            offset = model.parse_size(partition.get("offset", 0))
        except (ValueError, TypeError):
            continue

        if offset % block_size != 0:
            errors.append(
                ValidationError(
                    f"Partition '{partition.get('name', '?')}' in NAND region '{region}' has offset 0x{offset:X}, "
                    f"which is not aligned to block_size 0x{block_size:X}"
                )
            )

    return errors


def validate_name(name: str, partition_idx: int) -> list[ValidationError]:
    if not name:
        return [ValidationError(f"Partition {partition_idx}: 'name' is required")]
    if name[0].isdigit():
        return [ValidationError(f"Partition '{name}': name cannot start with a digit")]
    if not name.islower() or not re.fullmatch(r"[a-z0-9_]+", name):
        return [
            ValidationError(
                f"Partition '{name}': name must contain only lowercase letters, digits, and underscores"
            )
        ]
    return []


def validate_type(ptype: str, partition_name: str) -> list[ValidationError]:
    valid_types = ("app", "bootloader", "data", "ftab")
    if not ptype:
        return [ValidationError(f"Partition '{partition_name}': 'type' is required")]
    if ptype not in valid_types:
        return [
            ValidationError(
                f"Partition '{partition_name}': unknown type '{ptype}', "
                f"valid types are: {', '.join(valid_types)}"
            )
        ]
    return []


def validate_region(region: str, partition_name: str, chip_config: dict) -> list[ValidationError]:
    if not region:
        return [ValidationError(f"Partition '{partition_name}': 'region' is required")]
    if region in chip_config.get("mpi", {}) or region in chip_config.get("sdmmc", {}):
        return []
    if region in ("hpsys_ram", "lpsys_ram") or region.startswith(("mpi", "sdmmc", "psram")):
        return []
    return [
        ValidationError(
            f"Partition '{partition_name}': unknown region '{region}'", severity="warning"
        )
    ]


def validate_size(value, field_name: str, partition_name: str) -> list[ValidationError]:
    try:
        if model.parse_size(value) < 0:
            return [
                ValidationError(f"Partition '{partition_name}': {field_name} cannot be negative")
            ]
    except (ValueError, TypeError) as e:
        return [
            ValidationError(
                f"Partition '{partition_name}': invalid {field_name} value '{value}': {e}"
            )
        ]
    return []


def validate_exec(
    exec_def, partition_name: str, chip_config: dict, core: str | None
) -> list[ValidationError]:
    """Validate exec structure and address parsing."""
    errors = []

    if exec_def is None:
        return errors

    if not isinstance(exec_def, dict):
        errors.append(
            ValidationError(
                f"Partition '{partition_name}': 'exec' must be a dict with keys {{region, offset}}"
            )
        )
        return errors

    exec_region = exec_def.get("region", "")
    exec_offset = exec_def.get("offset", 0)

    if not exec_region:
        errors.append(
            ValidationError(
                f"Partition '{partition_name}': exec.region is required when exec is present"
            )
        )
        return errors

    errors.extend(validate_region(str(exec_region), f"{partition_name}.exec", chip_config))
    errors.extend(validate_size(exec_offset, "exec.offset", partition_name))

    # Try resolving address (this may still succeed for unknown region but is useful for early errors)
    try:
        model.resolve_region_address(
            str(exec_region), model.parse_size(exec_offset), chip_config, core=core
        )
    except (ValueError, TypeError) as e:
        errors.append(
            ValidationError(f"Partition '{partition_name}': failed to resolve exec address: {e}")
        )

    return errors


def validate_sections(sections: Any, partition: dict) -> list[ValidationError]:
    """Validate structured selectors used by resource and ACPU code partitions."""
    errors = []
    pname = partition.get("name", "?")

    if sections is None:
        return []
    extra_acpu_image = model.is_acpu_code_partition_v3(
        partition
    ) and model.get_acpu_code_rom_indexes(partition)
    if not (model.is_app_ex_partition_v3(partition) or extra_acpu_image):
        errors.append(
            ValidationError(
                f"Partition '{pname}': 'sections' is only supported for type='app' subtype='ex' "
                f"or for an ACPU code image naming its '.rom<N>' output section"
            )
        )
        return errors

    if not isinstance(sections, list):
        errors.append(ValidationError(f"Partition '{pname}': 'sections' must be a list"))
        return errors

    seen = set()
    for idx, item in enumerate(sections):
        if not isinstance(item, dict):
            errors.append(
                ValidationError(
                    f"Partition '{pname}': sections[{idx}] must be a mapping with keys {{section, object?}}"
                )
            )
            continue

        extra_keys = sorted(set(item.keys()) - {"section", "object"})
        if extra_keys:
            errors.append(
                ValidationError(
                    f"Partition '{pname}': sections[{idx}] contains unsupported key(s): {', '.join(extra_keys)}"
                )
            )

        section = str(item.get("section") or "").strip()
        if not section:
            errors.append(
                ValidationError(f"Partition '{pname}': sections[{idx}].section is required")
            )
            continue
        if not section.startswith("."):
            errors.append(
                ValidationError(f"Partition '{pname}': sections[{idx}].section must start with '.'")
            )

        obj = item.get("object")
        obj_norm = ""
        if obj is not None:
            obj_norm = model.normalize_selector_object_name(obj)
            if not obj_norm:
                errors.append(
                    ValidationError(f"Partition '{pname}': sections[{idx}].object cannot be empty")
                )
            elif any(ch.isspace() for ch in obj_norm):
                errors.append(
                    ValidationError(
                        f"Partition '{pname}': sections[{idx}].object cannot contain whitespace"
                    )
                )

        key = (obj_norm, section)
        if key in seen:
            errors.append(
                ValidationError(f"Partition '{pname}': duplicate selector in sections[{idx}]")
            )
        else:
            seen.add(key)

    return errors


def _require_one(partitions: list[dict], kind: str) -> list[ValidationError]:
    names = [part.get("name", "?") for part in partitions if part.get("type") == kind]
    if not names:
        return [ValidationError(f"No partition with type='{kind}' found")]
    if len(names) > 1:
        return [ValidationError(f"Multiple {kind} partitions found: {', '.join(names)}")]
    return []


def validate_factory_unique_by_core(partitions: list[dict]) -> list[ValidationError]:
    """Validate: at most one factory app per core (ACPU may carry several images)."""
    errors = []
    seen: dict[str, list[str]] = {}

    for p in partitions:
        if p.get("type") != "app" or p.get("subtype") != "factory":
            continue
        core = (p.get("core") or "HCPU").upper()
        # One ACPU project may build several code images out of a single ELF, so the
        # ACPU core is allowed to own more than one factory partition; those extra
        # images are validated by validate_acpu_code_partitions().
        if core == "ACPU":
            continue
        seen.setdefault(core, []).append(p.get("name", "?"))

    for core, names in seen.items():
        if len(names) > 1:
            errors.append(
                ValidationError(
                    f"Multiple factory app partitions found for core {core}: {', '.join(names)}"
                )
            )

    return errors


def validate_acpu_code_partitions(
    partitions: list[dict],
    chip_config: dict | None = None,
) -> list[ValidationError]:
    """Validate the ACPU code partitions, including extra multi-image partitions.

    One ACPU project may build several code images from a single ELF: the first
    image keeps its code in the project code artifact, while every further image is
    declared as its own app/factory/core=ACPU partition naming the ELF output
    section that holds its code ('.rom<N>', N >= 2) - which also gives the artifact
    suffix ER_IROM<N>.bin.

    An image on XIP-capable storage (NOR) may omit `exec`: it executes in place
    from its storage region. Any other storage needs an explicit exec region, because
    the image must be copied into RAM/PSRAM before it runs.
    """
    errors = []
    acpu_parts = [p for p in partitions if model.is_acpu_code_partition_v3(p)]
    if not acpu_parts:
        return errors

    indexes: dict[int, str] = {}
    primary: list[str] = []
    for p in acpu_parts:
        pname = p.get("name", "?")
        if (
            not isinstance(p.get("exec"), dict)
            and model.get_region_memory_type(p.get("region", ""), chip_config or {}) != "nor"
        ):
            errors.append(
                ValidationError(
                    f"Partition '{pname}': ACPU code partition must provide "
                    f"'exec: {{region, offset}}' unless it runs in place from NOR"
                )
            )

        rom_indexes = model.get_acpu_code_rom_indexes(p)
        if len(rom_indexes) > 1:
            errors.append(
                ValidationError(
                    "Partition '{}': at most one '.rom<N>' section is allowed (got {})".format(
                        pname, ", ".join(f".rom{n}" for n in rom_indexes)
                    )
                )
            )

        # The first image owns region 1 and keeps its code in the code artifact.
        expected_region = 1
        if not rom_indexes:
            primary.append(pname)
        else:
            rom_index = rom_indexes[0]
            expected_region = rom_index
            if rom_index < 2 or rom_index > _ACPU_CODE_ROM_INDEX_MAX:
                errors.append(
                    ValidationError(
                        f"Partition '{pname}': '.rom{rom_index}' is out of range "
                        f"(.rom2..rom{_ACPU_CODE_ROM_INDEX_MAX})"
                    )
                )
            if rom_index in indexes:
                errors.append(
                    ValidationError(
                        f"Partition '{pname}': '.rom{rom_index}' is already used by '{indexes[rom_index]}'"
                    )
                )
            else:
                indexes[rom_index] = pname

        # The legacy macro alias and the ELF section must describe the same image.
        for alias in p.get("aliases") or []:
            match = re.match(r"^ACPU_CODE_LOAD_REGION(\d+)$", str(alias or "").strip().upper())
            if match and int(match.group(1)) != expected_region:
                errors.append(
                    ValidationError(
                        f"Partition '{pname}': alias '{alias}' does not match image "
                        f"{expected_region}{f' (.rom{expected_region})' if rom_indexes else ' (first image)'}"
                    )
                )

        # The header generator strips a trailing image number from
        # the APP_<NAME>_CODE<N> prefix, so a disagreeing suffix would name a
        # different image than ACPU_CODE_REGION<N>_*.
        suffix = get_acpu_code_name_suffix(pname)
        if suffix is not None and suffix != expected_region:
            errors.append(
                ValidationError(
                    f"Partition '{pname}': name suffix {suffix} does not match image "
                    f"{expected_region}{f' (.rom{expected_region})' if rom_indexes else ' (first image)'}"
                )
            )

    if len(primary) != 1:
        errors.append(
            ValidationError(
                "Exactly one ACPU code partition must stay without a '.rom<N>' section (the image "
                "whose code stays in the code artifact); found {}: {}".format(
                    len(primary), ", ".join(primary) if primary else "none"
                )
            )
        )

    return errors


def validate_name_unique(partitions: list[dict]) -> list[ValidationError]:
    errors = []
    seen: dict[str, int] = {}
    for idx, p in enumerate(partitions):
        name = p.get("name", "")
        if not name:
            continue
        if name in seen:
            errors.append(
                ValidationError(
                    f"Duplicate partition name '{name}' found at indices {seen[name]} and {idx}"
                )
            )
        else:
            seen[name] = idx
    return errors


def validate_aliases_conflict(partitions: list[dict]) -> list[ValidationError]:
    errors = []
    owner: dict[str, str] = {}

    for p in partitions:
        pname = p.get("name", "?")
        aliases = p.get("aliases", []) or []
        if not isinstance(aliases, list):
            continue
        for a in aliases:
            a_norm = str(a).strip().upper()
            if not a_norm:
                continue
            if a_norm in owner and owner[a_norm] != pname:
                errors.append(
                    ValidationError(
                        f"Alias macro base '{a_norm}' is used by multiple partitions: {owner[a_norm]} and {pname}"
                    )
                )
            else:
                owner[a_norm] = pname

    return errors


def validate_no_overlap(partitions: list[dict], chip_config: dict) -> list[ValidationError]:
    """Validate partitions don't overlap within same region"""
    errors = []

    region_partitions = {}
    for p in partitions:
        region = p.get("region", "")
        # Internal RAM has independent boot and application lifetimes. The
        # product allocation checks those windows after binding each image.
        if region.startswith(("hpsys", "lpsys")):
            continue
        try:
            offset = model.parse_size(p.get("offset", 0))
            size = model.parse_size(p.get("size", 0))
        except (ValueError, TypeError):
            continue  # Already reported by validate_size.
        region_partitions.setdefault(region, []).append((p.get("name", "?"), offset, offset + size))

    for region, parts in region_partitions.items():
        parts.sort(key=lambda x: x[1])
        for (name1, start1, end1), (name2, start2, end2) in pairwise(parts):
            if end1 > start2:
                errors.append(
                    ValidationError(
                        f"Partitions '{name1}' and '{name2}' overlap in region '{region}' "
                        f"(0x{start1:X}-0x{end1:X} vs 0x{start2:X}-0x{end2:X})"
                    )
                )

    return errors


def validate_sf32lb52_storage_reservations(
    ptab_obj, partitions: list[dict], chip_config: dict
) -> list[ValidationError]:
    """Every active SF32LB52 SD or NAND region must include its reserved data."""
    if ptab_obj.chip_series != "sf32lb52":
        return []
    regions = {
        p["region"]
        for p in partitions
        if p.get("region")
        and (p.get("type") in ("ftab", "bootloader", "app") or is_fal_partition(p))
    }
    errors = []
    for region in sorted(regions):
        kind = model.get_region_memory_type(region, chip_config)
        if kind not in ("nand", "sd"):
            continue
        if (
            kind == "nand"
            and _nand_block_info(region, chip_config)[0] not in NAND_BLOCK_SIZE_CHOICES
        ):
            continue
        for expected in storage_defaults(region, kind, chip_config):
            if expected["type"] == "data":
                errors.extend(_validate_reserved_partition(partitions, expected))
    return errors


def validate_sf32lb52_nand_boot_layout(
    ptab_obj, partitions: list[dict], chip_config: dict
) -> list[ValidationError]:
    """Check ROM offsets against the same geometry used for implicit partitions."""
    if ptab_obj.chip_series != "sf32lb52":
        return []
    errors = []
    for part in partitions:
        region = part["region"]
        if model.get_region_memory_type(region, chip_config) != "nand":
            continue
        block_size, _ = _nand_block_info(region, chip_config)
        if block_size not in NAND_BLOCK_SIZE_CHOICES:
            continue
        kind = part["type"]
        if kind not in ("bootloader", "ftab"):
            continue
        expected = next(
            p for p in storage_defaults(region, "nand", chip_config) if p["type"] == kind
        )
        try:
            offset = model.parse_size(part["offset"])
            size = model.parse_size(part["size"])
        except (TypeError, ValueError):
            continue  # Already reported by validate_size.
        if kind == "ftab" and part["name"] == "flash_table":
            if offset != expected["offset"] or size != expected["size"]:
                errors.append(
                    ValidationError(
                        f"SF32LB52 NAND region '{region}' flash_table must use "
                        f"offset=0x{expected['offset']:X}, size=0x{expected['size']:X}"
                    )
                )
        elif kind == "bootloader" and offset != expected["offset"]:
            errors.append(
                ValidationError(
                    f"SF32LB52 NAND region '{region}' bootloader must use offset=0x{expected['offset']:X} "
                    f"for block_size 0x{block_size:X}"
                )
            )
    return errors


def validate_sf32lb57_acpu_ram_data(ptab_obj, partitions: list[dict]) -> list[ValidationError]:
    """SF32LB57 ACPU images need an explicit ACPU RAM window.

    The 57 series runs ACPU code from PSRAM but keeps .data/.bss/stack in
    hpsys_ram, and its board headers derive HEAP_END from ACPU_RAM_DATA_*.
    Unlike the 58 series, the code region is not the RAM window, so the
    window cannot be inferred from the ACPU app partition.
    """
    errors: list[ValidationError] = []
    if ptab_obj.chip_series != "sf32lb57":
        return errors

    if not any(
        str(partition.get("type") or "").strip() == "app"
        and str(partition.get("core") or "").strip().upper() == "ACPU"
        for partition in partitions
    ):
        return errors

    has_acpu_ram = any("ACPU_RAM_DATA" in _partition_tags(p) for p in partitions)
    if not has_acpu_ram:
        errors.append(
            ValidationError(
                "SF32LB57 ACPU images require an 'acpu_ram_data' partition "
                "(or an 'ACPU_RAM_DATA' alias) in hpsys_ram: the ACPU HEAP_END "
                "and linker script resolve ACPU_RAM_DATA_* from it"
            )
        )
    return errors


def validate_ptab_v3(ptab_obj) -> list[ValidationError]:
    """Run all validations on a ptab v3 object"""
    errors = []

    # Header checks
    if ptab_obj.version != "3":
        errors.append(ValidationError("ptab.yaml: version must be 3"))
    chip = getattr(ptab_obj, "chip", "") or ""
    if not str(chip).strip():
        errors.append(ValidationError("ptab.yaml: 'chip' is required"))

    chip_config = ptab_obj.get_chip_config()
    partitions = ptab_obj.partitions

    errors.extend(validate_name_unique(partitions))
    errors.extend(validate_aliases_conflict(partitions))

    # Per-partition validations
    for idx, p in enumerate(partitions):
        pname = p.get("name", f"partition_{idx}")
        errors.extend(validate_name(p.get("name", ""), idx))
        errors.extend(validate_type(p.get("type", ""), pname))
        errors.extend(validate_region(p.get("region", ""), pname, chip_config))
        errors.extend(validate_size(p.get("offset", 0), "offset", pname))
        errors.extend(validate_size(p.get("size", 0), "size", pname))
        errors.extend(validate_exec(p.get("exec"), pname, chip_config, p.get("core")))
        errors.extend(validate_sections(p.get("sections"), p))

        # Auto-exported FAL partitions must live on a region that maps to a
        # known FAL device macro.
        if is_fal_partition(p):
            region = str(p.get("region", "") or "").strip()
            if not fal_device(region):
                errors.append(
                    ValidationError(
                        f"Partition '{pname}': partitions that auto-generate FAL_PART_TABLE entries must use region 'mpi1'..'mpi5' or 'sdmmc1'/'sdmmc2' (got '{region}')"
                    )
                )

        if p.get("type") == "data" and p.get("subtype") == "flashdb_kv":
            # Partition `name` is used as the FlashDB KV DB name and the FAL
            # partition name string. Legacy names like `kvdb_dfu_region` are
            # not supported and would generate wrong macros / FAL entries.
            m = re.match(r"^kvdb_(.+)_region$", str(pname).strip(), flags=re.IGNORECASE)
            if m:
                db_hint = (m.group(1) or "").strip().lower()
                if db_hint:
                    errors.append(
                        ValidationError(
                            f"Partition '{pname}': flashdb_kv name must be the DB/FAL partition name (e.g. '{db_hint}'), not legacy '{pname}'"
                        )
                    )
                else:
                    errors.append(
                        ValidationError(
                            f"Partition '{pname}': flashdb_kv name must be the DB/FAL partition name (e.g. 'dfu', 'ble'), not legacy '{pname}'"
                        )
                    )

    # Global validations
    errors.extend(_require_one(partitions, "bootloader"))
    errors.extend(_require_one(partitions, "ftab"))
    errors.extend(validate_factory_unique_by_core(partitions))
    errors.extend(validate_acpu_code_partitions(partitions, chip_config))
    errors.extend(validate_nand_memory_block_sizes(ptab_obj))
    errors.extend(validate_nand_partition_alignment(partitions, chip_config))
    errors.extend(validate_sf32lb52_storage_reservations(ptab_obj, partitions, chip_config))
    errors.extend(validate_sf32lb52_nand_boot_layout(ptab_obj, partitions, chip_config))
    errors.extend(validate_sf32lb57_acpu_ram_data(ptab_obj, partitions))

    # Bootloader must have exec (execution address)
    bootloaders = [p for p in partitions if p.get("type") == "bootloader"]
    if len(bootloaders) == 1 and not isinstance(bootloaders[0].get("exec"), dict):
        errors.append(ValidationError("bootloader partition must provide 'exec: {region, offset}'"))

    errors.extend(validate_no_overlap(partitions, chip_config))

    return errors
