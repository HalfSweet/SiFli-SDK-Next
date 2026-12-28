"""Emit a re-loadable v3 table and image-specific C views from one Bazel plan."""

import json
import sys
from pathlib import Path

from ruamel.yaml import YAML

from .header import render_resolved

FIELDS = (
    "name",
    "type",
    "subtype",
    "core",
    "region",
    "offset",
    "size",
    "exec",
    "aliases",
    "attrs",
    "sections",
)


def _ordered(value):
    # Bazel sorts JSON keys before the action. Match its nested map order in
    # CLI exports while preserving partition, selector and device list order.
    if isinstance(value, dict):
        return {key: _ordered(value[key]) for key in sorted(value)}
    if isinstance(value, list):
        return [_ordered(item) for item in value]
    return value


def document(table):
    """Strip resolved fields from the effective PTAB for YAML serialization."""
    parts = [table["partitions"][key] for key in table["order"]]
    result = {"version": 3, "chip": table["chip"]}
    if table["memory"]:
        result["memory"] = _ordered(table["memory"])
    result["partitions"] = [{key: _ordered(p[key]) for key in FIELDS if key in p} for p in parts]
    return result


def dump_table(table, stream):
    writer = YAML(typ="safe", pure=True)
    writer.default_flow_style = False
    writer.sort_base_mapping_type_on_output = False
    writer.dump(document(table), stream)


def generate(source, output, *headers):
    plan = json.loads(source.read_bytes())
    table = plan["ptab"]
    parts = [table["partitions"][key] for key in table["order"]]
    with output.open("w", encoding="utf-8") as stream:
        dump_table(table, stream)

    for path, image in zip(headers, plan["images"], strict=True):
        block = render_resolved(parts, image["name"], image["core"])
        layout = "".join(f"#define {k} {v}\n" for k, v in plan["defines"].items())
        path.write_text("#pragma once\n" + block + layout, encoding="utf-8")


if __name__ == "__main__":
    generate(*map(Path, sys.argv[1:]))
