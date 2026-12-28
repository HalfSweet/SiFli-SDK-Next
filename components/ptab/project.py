"""Select a v3 table and track every input that can change the effective layout."""

import json
from pathlib import Path

from tools.resources import ConfigError
from tools.yaml_io import read_yaml

from .address import memory_region
from .model import PtabV3
from .overlay import merge_ptab_v3
from .resolve import resolve_ptab

SCHEMA = json.loads(Path(__file__).with_name("schema.json").read_text(encoding="utf-8"))


def product_table(project, folder, board, silicon, inputs, validate, external=()):
    """Project replacements take precedence by specificity. Overlays compose in reverse."""
    board_table = folder / "ptab.yaml"
    directories = [
        ("project", project),
        ("chip", project / board["soc"]),
        ("board", project / folder.name),
    ]
    replacements = []
    overlays = []
    for layer, directory in directories:
        for filename, collection in [("ptab.yaml", replacements), ("ptab.overlay.yaml", overlays)]:
            path = directory / filename
            if path.is_symlink() or (directory != project and directory.is_symlink()):
                raise ConfigError(f"{path}: expected a project-local PTAB file")
            # Watch absent candidates too, so a new overlay invalidates the Bazel plan.
            inputs.add(path.resolve())
            if path.is_file():
                collection.append((layer, path))
    if replacements and overlays:
        raise ConfigError("Project-level ptab.yaml and ptab.overlay.yaml cannot be used together")
    base = replacements[-1][1] if replacements else board_table
    inputs.add(base.resolve())

    def load(path, kind):
        doc = read_yaml(path)
        validate(doc, {**SCHEMA, "$ref": f"#/$defs/{kind}"}, str(path))
        return doc

    doc = load(base, "table")
    chip = doc["chip"].upper()
    if chip not in {board["part"].upper(), board["soc"].upper(), silicon.series.upper()}:
        raise ConfigError(f"{base}: ptab chip {chip} differs from board {board['part']}")
    # A family-level declaration inherits the fitted package and its SiP devices.
    doc["chip"] = board["part"].upper()
    # The board profile describes devices outside the package. A table may repeat them.
    declared = {memory_region(device) for device in doc.get("memory", [])}
    if missing := [device for device in external if device["mpi"] not in declared]:
        doc["memory"] = doc.get("memory", []) + missing
    patches = [(layer, path, load(path, "overlay")) for layer, path in overlays]
    try:
        effective, _ = merge_ptab_v3(base, doc, patches, silicon=silicon)
        table = resolve_ptab(PtabV3(base, effective, silicon=silicon))
    except ValueError as exc:
        raise ConfigError(f"{base}: {exc}") from exc
    # The board belongs to the SDK or to this project. Neither absolute path enters the plan.
    owner = folder.parents[2] if base == board_table else project
    table["source"] = base.relative_to(owner).as_posix()
    table["overlays"] = [path.relative_to(project).as_posix() for _, path in overlays]
    return table
