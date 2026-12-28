# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 declarations and ELF selectors from SiFli-SDK tools/build/ptab.py."""

import copy
import re
from pathlib import Path

from .address import (
    canonical_region,
    chip_series,
    convert_to_cbus_addr,
    get_download_addr_v3,
    get_region_memory_type,
    load_chip_config,
    memory_config,
    parse_size,
    resolve_region_address,
)
from .defaults import with_defaults

__all__ = [
    "PtabV3",
    "canonical_region",
    "chip_series",
    "convert_to_cbus_addr",
    "get_acpu_code_rom_index",
    "get_acpu_code_rom_indexes",
    "get_download_addr_v3",
    "get_partition_selectors_v3",
    "get_region_memory_type",
    "is_acpu_code_partition_v3",
    "is_app_ex_partition_v3",
    "iter_acpu_code_ext_partitions_v3",
    "iter_int_res_partitions_v3",
    "load_chip_config",
    "load_ptab",
    "normalize_partition_sections",
    "normalize_selector_object_name",
    "parse_size",
    "resolve_region_address",
]


def normalize_selector_object_name(obj):
    return str(obj or "").strip().lstrip("*").removesuffix(".o").strip()


def normalize_partition_sections(sections):
    """Expand section shorthand and deduplicate selectors in declaration order."""
    if isinstance(sections, dict):
        sections = [sections]
    if not isinstance(sections, list):
        return []
    normalized = []
    seen = set()
    for item in sections:
        if isinstance(item, str):
            item = {"section": item}
        if not isinstance(item, dict):
            raise TypeError("ptab: expected a section selector")
        section = str(item.get("section") or "").strip()
        obj = normalize_selector_object_name(item.get("object"))
        if not section:
            raise ValueError("ptab: selector requires a section name")
        if (obj, section) not in seen:
            seen.add((obj, section))
            normalized.append({"section": section, **({"object": obj} if obj else {})})
    return normalized


def get_partition_selectors_v3(partition):
    """An app/ex partition implicitly gathers sections named after itself."""
    name = partition.get("name", "").strip()
    sections = normalize_partition_sections(partition.get("sections"))
    if not name:
        return sections
    default = {"section": f".{name.upper()}*"}
    return [default, *(item for item in sections if item != default)]


def is_app_ex_partition_v3(partition):
    return partition.get("type") == "app" and partition.get("subtype") == "ex"


def is_acpu_code_partition_v3(partition):
    return (
        partition.get("type") == "app"
        and partition.get("subtype") == "factory"
        and partition.get("core", "").upper() == "ACPU"
    )


def get_acpu_code_rom_indexes(partition):
    return [
        int(match[1])
        for item in normalize_partition_sections(partition.get("sections"))
        if (match := re.fullmatch(r"\.rom(\d+)", item["section"], re.IGNORECASE))
    ]


def get_acpu_code_rom_index(partition):
    indexes = get_acpu_code_rom_indexes(partition)
    return indexes[0] if indexes else None


def iter_int_res_partitions_v3(ptab_obj, core=None):
    """Return resource partitions attached to a specific image."""
    return [
        part
        for part in ptab_obj.partitions
        if is_app_ex_partition_v3(part)
        and part.get("core", "HCPU").upper() == (core or "HCPU").upper()
    ]


def iter_acpu_code_ext_partitions_v3(ptab_obj):
    """Describe extra ACPU images in ROM index order for linker and image generators."""
    images = []
    for part in ptab_obj.partitions:
        if not is_acpu_code_partition_v3(part):
            continue
        index = get_acpu_code_rom_index(part)
        if index is None:
            continue
        section = f".rom{index}"
        selectors = [item for item in part["sections"] if item["section"].lower() != section]
        target = part.get("exec", part)
        images.append(
            {
                "name": part["name"],
                "rom_index": index,
                "image": f"ER_IROM{index}",
                "keil_region": f"ER_IROM{index}",
                "section": section,
                "size": parse_size(part["size"]),
                "storage_region": part["region"],
                "storage_offset": parse_size(part["offset"]),
                "exec_region": target["region"],
                "exec_offset": parse_size(target["offset"]),
                "selectors": selectors or [{"section": f"{section}*"}],
            }
        )
    return sorted(images, key=lambda item: (item["rom_index"], item["name"]))


def _normalize_partition(part):
    if not isinstance(part, dict):
        raise TypeError("ptab: expected a partition mapping")
    result = {
        "name": str(part.get("name") or "").strip(),
        "type": str(part.get("type") or "").strip(),
        "region": str(part.get("region") or "").strip(),
        "offset": part.get("offset", 0),
        "size": part.get("size", 0),
    }
    for key in ("subtype", "core"):
        if value := str(part.get(key) or "").strip():
            result[key] = value
    if attrs := part.get("attrs"):
        if not isinstance(attrs, dict):
            raise ValueError("ptab: attrs must be a mapping")
        result["attrs"] = copy.deepcopy(attrs)
    aliases = part.get("aliases") or []
    if isinstance(aliases, str):
        aliases = [aliases]
    if aliases:
        result["aliases"] = [str(alias).strip() for alias in aliases if str(alias).strip()]
    if part.get("exec") is not None:
        target = part["exec"]
        if not isinstance(target, dict) or not target.get("region"):
            raise ValueError(f"ptab: {result['name']} requires exec.region")
        result["exec"] = {"region": target["region"].strip(), "offset": target.get("offset", 0)}
    if sections := normalize_partition_sections(part.get("sections")):
        result["sections"] = sections
    return result


class PtabV3:
    """Normalized partition declarations, device geometry and implicit windows."""

    def __init__(self, path, data, *, silicon=None):
        self.path = str(Path(path).absolute())
        if not isinstance(data, dict) or str(data.get("version", 3)) != "3":
            raise ValueError(f"{path}: expected ptab v3")
        if not isinstance(data.get("partitions"), list):
            raise TypeError(f"{path}: v3 ptab must define 'partitions' as a list")
        self.version = "3"
        self.chip = data.get("chip", "")
        self.chip_series = chip_series(self.chip)
        self._memory = copy.deepcopy(data.get("memory") or [])
        self._chip_config = memory_config(self.chip, self._memory, silicon=silicon)
        parts = [_normalize_partition(p) for p in data["partitions"]]
        self._partitions = with_defaults(parts, self._chip_config)

    def is_v3(self):
        return True

    @property
    def partitions(self):
        return copy.deepcopy(self._partitions)

    @property
    def memory(self):
        return copy.deepcopy(self._memory)

    def get_chip_config(self):
        return self._chip_config


def load_ptab(path, *, silicon=None):
    """Load a strict YAML v3 partition table, without any build-system globals."""
    from tools.yaml_io import read_yaml

    return PtabV3(path, read_yaml(Path(path)), silicon=silicon)
