# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB usage reports adapted from SiFli-SDK tools/sdk_py_actions/ptab_ext.py."""

from itertools import groupby

from .address import canonical_region, resolve_region_address


def _capacity(region, config):
    physical = canonical_region(region)
    if region.startswith(("hpsys", "lpsys")):
        banks = config.get("ram", {}).get(region[:5], {}).get("ram", {})
        # A bank may be visible to several cores. Count its capacity only once.
        total = 0
        for bank in banks.values():
            for core in ("hcpu", "lcpu", "acpu"):
                if size := bank.get(core, {}).get("size"):
                    total += size
                    break
        return total or None
    capacity = config["memory_info"].get(physical, {}).get("size")
    window = config["mpi"].get(physical, {})
    return (
        capacity
        or (window.get("xip") or {}).get("size")
        or window.get("base", {}).get("size")
        or None
    )


def _hex(value):
    return f"0x{value:08X}" if value is not None else None


def _span(region, start, end):
    return {
        "region": region,
        "offset": start,
        "end_offset": end,
        "size_bytes": end - start,
        "offset_hex": _hex(start),
        "end_offset_hex": _hex(end),
        "size_hex": _hex(end - start),
    }


def _entries(part):
    for kind, source, address, mem in (
        ("storage", part, part.get("address"), part["memory_type"]),
        ("exec", part.get("exec"), part.get("exec_addr"), part.get("exec_type")),
    ):
        if not source or not part["size"]:
            continue
        raw = source["region"]
        physical = canonical_region(raw)
        if kind == "exec" and physical == canonical_region(part["region"]):
            continue
        region = physical.replace("mpi", "psram") if mem == "psram" else physical
        offset = source["offset"]
        yield {
            **_span(region, offset, offset + part["size"]),
            **{key: part.get(key) for key in ("name", "type", "subtype", "core")},
            "source_region": raw,
            "kind": kind,
            "memory_type": mem,
            "address": address,
            "address_hex": _hex(address),
        }


def _summarize(region, rows, config, gaps, overlaps):
    """Count a union of intervals, including multiple stages sharing one RAM range."""
    total = _capacity(region, config)
    mem = rows[0]["memory_type"]
    try:
        sbus, cbus = resolve_region_address(region, 0, config)
        base = cbus if mem == "nor" else sbus
    except ValueError:
        base = None
    cursor = used = 0
    active = []
    first = len(overlaps)
    for row in rows:
        start, end = row["offset"], row["end_offset"]
        if total is not None and cursor < min(start, total):
            gaps.append(_span(region, cursor, min(start, total)))
        used += max(0, end - max(start, cursor))
        cursor = max(cursor, end)
        # RAM claims are checked by the product's lifetime-aware resource planner.
        if mem in {"ram", "psram"} or row["kind"] != "storage":
            continue
        active = [prev for prev in active if prev["end_offset"] > start]
        for prev in active:
            overlaps.append(
                {
                    **_span(region, start, min(end, prev["end_offset"])),
                    "entries": [prev["name"], row["name"]],
                    "kinds": ["storage", "storage"],
                }
            )
        active.append(row)
    if total is not None and cursor < total:
        gaps.append(_span(region, cursor, total))
    free = max(0, total - used) if total is not None else None
    return {
        "name": region,
        "memory_type": mem,
        "base_address": base,
        "base_address_hex": _hex(base),
        "total_bytes": total,
        "total_hex": _hex(total),
        "used_bytes": used,
        "used_hex": _hex(used),
        "free_bytes": free,
        "free_hex": _hex(free),
        "usage_percent": used * 100 / total if total else None,
        "entry_count": len(rows),
        "overlap_count": len(overlaps) - first,
    }


def usage_data(table, config, issues=(), *, board=None, project=None):
    """Summarize the resolved storage and execution views of a PTAB v3 plan."""
    entries = sorted(
        (e for part in table["partitions"].values() for e in _entries(part)),
        key=lambda e: (e["region"], e["offset"], e["kind"], e["name"]),
    )
    gaps, overlaps = [], []
    regions = [
        _summarize(name, list(rows), config, gaps, overlaps)
        for name, rows in groupby(entries, key=lambda e: e["region"])
    ]
    regions.sort(key=lambda r: (r["base_address"] is None, r["base_address"], r["name"]))
    overlays = table.get("overlays", [])
    return {
        "schema_version": 1,
        "metadata": {
            "chip": table["chip"],
            "chip_dir": table["series"] + "x",
            "board": board,
            "project_dir": project,
            "base_path": table.get("source"),
            "uses_overlay": bool(overlays),
            "overlay_paths": overlays,
        },
        "regions": regions,
        "partitions": entries,
        "gaps": gaps,
        "overlaps": overlaps,
        "validation": {
            kind + "s": sum(i.severity == kind for i in issues) for kind in ("error", "warning")
        },
    }
