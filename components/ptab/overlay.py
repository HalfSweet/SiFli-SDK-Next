# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 overlay semantics from SiFli-SDK tools/build/ptab.py."""

import copy
from pathlib import Path

from tools.resources import ConfigError
from tools.yaml_io import read_yaml

from .model import PtabV3
from .validate import validate_ptab_v3

_REQUIRED = ("type", "region", "offset", "size")
_OPTIONAL = {"attrs", "aliases", "exec", "sections", "subtype", "core"}
_ALLOWED = {"name", "op", *_REQUIRED, *_OPTIONAL}


def _override(previous, changes):
    """Patch attributes by key. Other fields replace the entire previous value."""
    merged = dict(previous)
    for key, value in changes.items():
        if value is None and key in _OPTIONAL:
            merged.pop(key, None)
        elif key == "attrs":
            if not isinstance(value, dict):
                raise ConfigError("overlay attrs must be a mapping")
            attrs = {**(previous.get(key) or {}), **value}
            if attrs:
                merged[key] = attrs
        else:
            merged[key] = value
    return merged


def _apply(layer, path, overlay, partitions, operations):
    if not isinstance(overlay, dict):
        raise ConfigError(f"{path}: overlay file must be a YAML mapping")
    if extra := overlay.keys() - {"partitions"}:
        raise ConfigError(f"{path}: unsupported top-level key(s): {', '.join(sorted(extra))}")
    if not isinstance(overlay.get("partitions"), list):
        raise ConfigError(f"{path}: 'partitions' must be a list")

    positions = {part["name"].lower(): idx for idx, part in enumerate(partitions)}
    for index, item in enumerate(overlay["partitions"]):
        where = f"{path}: partitions[{index}]"
        if not isinstance(item, dict):
            raise ConfigError(f"{where} must be a mapping")
        if extra := item.keys() - _ALLOWED:
            raise ConfigError(f"{where} contains unsupported key(s): {', '.join(sorted(extra))}")
        name = str(item.get("name") or "").strip()
        if not name:
            raise ConfigError(f"{where} missing required field 'name'")

        position = positions.get(name.lower())
        explicit = item.get("op") is not None
        op = (
            str(item["op"]).strip().lower()
            if explicit
            else ("add" if position is None else "override")
        )
        changes = copy.deepcopy({k: v for k, v in item.items() if k not in ("op", "name")})
        if op == "override":
            if position is None:
                raise ConfigError(f"{where} override target '{name}' not found in base ptab")
            partitions[position] = _override(partitions[position], changes)
        elif op == "add":
            if position is not None:
                raise ConfigError(f"{where} add target '{name}' already exists")
            if missing := [key for key in _REQUIRED if key not in changes]:
                raise ConfigError(
                    f"{where} add entry '{name}' missing required field(s): {', '.join(missing)}"
                )
            positions[name.lower()] = len(partitions)
            partitions.append({"name": name, **changes})
        else:
            raise ConfigError(f"{where} has invalid op '{op}', expected 'override' or 'add'")
        operations.append(
            {
                "layer": layer,
                "kind": op,
                "mode": "explicit" if explicit else "inferred",
                "name": name,
                "fields": list(changes),
                "source": path,
            }
        )


def merge_ptab_v3(base_path, base_data, overlays, *, strict_validation=False, silicon=None):
    """Apply an ordered sequence of (layer, path, document) to a board table.

    Materializing the base first lets an overlay override implicit partitions.
    Validate the combined result so a later layer can complete an earlier change.
    """
    base = PtabV3(base_path, base_data, silicon=silicon)
    merged = copy.deepcopy(base_data)
    merged["partitions"] = base.partitions
    paths = {}
    operations = []
    for layer, path, overlay in overlays:
        paths[layer] = str(Path(path).absolute())
        _apply(layer, paths[layer], overlay, merged["partitions"], operations)

    table = PtabV3(base_path, merged, silicon=silicon) if operations else base
    issues = validate_ptab_v3(table)
    failures = [str(issue) for issue in issues if issue.severity == "error" or strict_validation]
    if failures:
        sources = " + ".join([str(base_path), *paths.values()])
        raise ConfigError(f"{sources}: invalid ptab v3 configuration:\n" + "\n".join(failures))
    return merged, {
        "base_path": base.path,
        "overlay_paths": {"chip": None, "board": None, **paths},
        "effective_path": None,
        "operations": operations,
        "validation": issues,
    }


def build_effective_ptab_v3(
    base_ptab_path,
    chip_overlay_path=None,
    board_overlay_path=None,
    strict_validation=False,
    *,
    project_overlay_path=None,
    silicon=None,
):
    """Read a board table and apply project, chip and board overlays in that order."""
    layers = [
        ("project", project_overlay_path),
        ("chip", chip_overlay_path),
        ("board", board_overlay_path),
    ]
    return merge_ptab_v3(
        base_ptab_path,
        read_yaml(Path(base_ptab_path)),
        [(layer, path, read_yaml(Path(path))) for layer, path in layers if path],
        strict_validation=strict_validation,
        silicon=silicon,
    )
