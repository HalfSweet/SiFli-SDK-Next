# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Export effective v3 tables or inspect their memory usage."""

import json
import sys
from math import ceil
from pathlib import Path

import click

from components.ptab.generate import document, dump_table
from components.ptab.model import PtabV3
from components.ptab.project import SCHEMA
from components.ptab.resolve import resolve_ptab
from components.ptab.usage import usage_data
from components.ptab.validate import validate_ptab_v3
from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.options import AS_JSON, MODE, OPTIONAL_PRODUCT, PRESET, resolve_product
from tools.config import ConfigError, Resolver, validate
from tools.yaml_io import read_yaml

EXTENSION_ID = "ptab"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None


def register(registry: CommandRegistry):
    registry.group("ptab", help="Inspect and export effective PTAB v3 layouts.")
    arguments = [OPTIONAL_PRODUCT]
    options = [
        PRESET,
        MODE,
        {
            "names": ["--file"],
            "type": click.Path(exists=True, dir_okay=False, path_type=Path),
            "help": "Read a standalone PTAB v3 YAML file instead of a product.",
        },
        {
            "names": ["-s", "--strict"],
            "is_flag": True,
            "help": "Treat validation warnings as errors.",
        },
    ]
    registry.command(
        "ptab/export",
        export,
        arguments=arguments,
        help="Export effective PTAB YAML, including defaults and overlays.",
        options=[
            *options,
            {
                "names": ["-o", "--output"],
                "type": click.Path(dir_okay=False, path_type=Path),
                "help": "Output file. Defaults to stdout.",
            },
        ],
    )
    registry.command(
        "ptab/usage",
        usage,
        arguments=arguments,
        help="Show storage and execution ranges, capacity and gaps.",
        options=[
            *options,
            AS_JSON,
            {
                "names": ["-f", "--format", "style"],
                "type": click.Choice(["layout", "table", "json"]),
                "default": "layout",
                "show_default": True,
            },
        ],
    )


def _load(product, file, preset, mode, strict):
    if file and (product or preset or mode):
        raise click.UsageError("--file cannot be combined with PRODUCT, --preset or --mode")
    board = project = None
    try:
        if file:
            raw = read_yaml(file)
            validate(raw, SCHEMA, str(file))
            obj = PtabV3(file, raw)
        else:
            product = resolve_product(product)
            source = product.source
            project = str(source.parent)
            plan = (
                Resolver()
                .resolve(source, preset=preset, target=product.selected_target(), mode=mode)
                .plan
            )
            board = plan["board"]
            if "ptab" not in plan:
                raise ConfigError(f"{source}: product has no PTAB")
            table = plan["ptab"]
            obj = PtabV3(table["source"], document(table))
        issues = validate_ptab_v3(obj)
        for issue in issues:
            click.echo(str(issue), err=True)
        if any(i.severity == "error" or strict for i in issues):
            raise ConfigError("PTAB validation failed")
        if file:
            table = resolve_ptab(obj)
            table["source"] = str(file.resolve())
        return table, obj.get_chip_config(), issues, board, project
    except ValueError as exc:
        raise ConfigError(str(exc)) from exc


def export(sdk_ctx, product, file, preset, mode, strict, output):
    table, *_ = _load(product, file, preset, mode, strict)
    if output:
        with output.open("w", encoding="utf-8") as stream:
            dump_table(table, stream)
    else:
        dump_table(table, sys.stdout)


def _bar(name, data, total, width=48):
    spans = [e for e in data["partitions"] + data["overlaps"] if e["region"] == name]
    total = total or max(e["end_offset"] for e in spans)
    cells = ["."] * width
    for span in spans:
        start = span["offset"] * width // total
        end = min(width, ceil(span["end_offset"] * width / total))
        mark = {"storage": "#", "exec": "="}.get(span.get("kind"), "!")
        cells[start:end] = [mark] * (end - start)
    return "".join(cells)


def _print_usage(data, layout):
    meta = data["metadata"]
    print(f"{meta['chip']}  {meta['base_path']}")
    for path in meta["overlay_paths"]:
        print(f"  + {path}")
    if layout:
        print("\nMemory Layout    # storage   = execution   . free   ! overlap")
        for r in data["regions"]:
            print(f"{r['name']:<14} {_bar(r['name'], data, r['total_bytes'])}")
    print("\nRegion Summary")
    print("Region         Type           Used (B)      Free (B)     Total (B)     Usage")
    for r in data["regions"]:
        percent = r["usage_percent"]
        usage = f"{percent:.1f}%" if percent is not None else "-"
        fields = " ".join(
            f"{r[k] if r[k] is not None else '-':>13}"
            for k in ("used_bytes", "free_bytes", "total_bytes")
        )
        print(f"{r['name']:<14} {r['memory_type']:<10}{fields} {usage:>9}")
    print("\nPartition Usage")
    print("Region         Kind       Address      Offset       Size (B)   Partition")
    for p in data["partitions"]:
        print(
            f"{p['region']:<14} {p['kind']:<10} {p['address_hex'] or '-':<12} {p['offset_hex']} {p['size_bytes']:>11}   {p['name']}"
        )
    for title, key in (("Free Ranges", "gaps"), ("Storage Overlaps", "overlaps")):
        if data[key]:
            print("\n" + title)
            for row in data[key]:
                print(
                    f"{row['region']:<14} [{row['offset_hex']}, {row['end_offset_hex']})  {row['size_bytes']} B",
                    *row.get("entries", []),
                )


def usage(sdk_ctx, product, file, preset, mode, strict, style, as_json):
    table, config, issues, board, project = _load(product, file, preset, mode, strict)
    data = usage_data(table, config, issues, board=board, project=project)
    if as_json or style == "json":
        print(json.dumps(data, indent=2))
    else:
        _print_usage(data, style == "layout")
