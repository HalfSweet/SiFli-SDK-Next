# Copyright (c) 2025 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Encode the unsigned SiFli ROM table from a resolved PTAB v3.

Slot assignment and descriptor policy follow SiFli-SDK tools/build/gen_ftab.py.
The build action consumes resolved storage and copy addresses directly so it
does not need a second copy of the board, chip or overlay configuration.
"""

import json
import struct
import sys
from pathlib import Path

from .format import (
    AUTO,
    BLOCK_SIZE,
    EMPTY,
    EXTENDED_IMAGES,
    MAGIC,
    RUNNING_IMAGES,
    TABLE_SIZE,
    Partition,
    Slot,
    Table,
    image_index,
    image_offset,
)


def _core(part):
    return (part.get("core") or "HCPU").upper()


def _acpu(part):
    return part.get("subtype") == "factory" and _core(part) == "ACPU"


def _extended_order(part):
    # An overlay can reorder partitions. Keep the numbered ACPU code regions
    # together in ROM order, followed by all other images in name order.
    if _acpu(part):
        return 0, part.get("rom_index", 0), part["name"]
    return 1, 0, part["name"]


def partition_slots(ptab: dict) -> dict[Slot, dict]:
    """Assign PTAB partitions to flash IDs, before filtering unbuilt images."""
    if ptab["version"] != 3:
        raise ValueError("expected ptab v3")
    slots = {}
    apps = []
    parts = ptab["partitions"]
    for name in ptab.get("order", parts):
        part = parts[name]
        kind, role = part["type"], part.get("subtype")
        if kind == "ftab":
            slots.setdefault(Slot.TABLE, part)
        elif kind == "data" and role == "calibration":
            slots.setdefault(Slot.CALIBRATION, part)
        elif kind == "bootloader":
            if "exec" not in part:
                raise ValueError("bootloader partition must provide exec for ftab generation")
            slots.setdefault(Slot.BOOTLOADER, part)
        elif kind == "app" and role not in ("ex", "ota"):
            # BL2 alone selects an update slot. The ROM table omits it.
            if part.get("memory_type") == "nand" and "exec" not in part:
                raise ValueError(f"{part['name']}: app on NAND must provide exec")
            apps.append(part)

    if Slot.TABLE not in slots:
        raise ValueError("ftab partition missing")
    if Slot.BOOTLOADER not in slots and ptab["series"] != "sf32lb55":
        raise ValueError("bootloader partition missing")

    # HCPU owns the factory slot. A DFU image from another core is allowed
    # only when there is no HCPU DFU image.
    for role, slot in (("factory", Slot.HCPU), ("dfu", Slot.LCPU)):
        candidates = [p for p in apps if p.get("subtype") == role]
        if candidates:
            primary = next((p for p in candidates if _core(p) == "HCPU"), None)
            if role == "factory" and not primary:
                raise ValueError("ptab v3 has no HCPU factory app partition")
            slots[slot] = primary or candidates[0]
            apps.remove(slots[slot])
    if len(apps) > len(EXTENDED_IMAGES):
        names = ", ".join(p["name"] for p in apps)
        raise ValueError(f"too many extra images for the ftab extended slots: {names}")
    slots.update(zip(EXTENDED_IMAGES, sorted(apps, key=_extended_order)))
    return slots


def _entry(part):
    # The bootloader's ROM slot can be larger than its declared copy length.
    size = part.get("exec_size", part["size"]) if part["type"] == "bootloader" else part["size"]
    base = part["address"]
    execution = part["xip_base"] if part["type"] in ("bootloader", "app") else 0
    # Check the values before ctypes can truncate a field to the ROM word size.
    if not 0 < part["size"] <= size < (1 << 32) or any(
        not 0 <= start <= (1 << 32) - size for start in (base, execution)
    ):
        raise ValueError("partition outside the ROM address space")
    return Partition(base=base, capacity=size, exec_base=execution)


def _encode(slots, image_sizes):
    optional = {
        part["name"]: part for slot, part in slots.items() if slot in (*EXTENDED_IMAGES, Slot.LCPU)
    }
    if Slot.LCPU in slots:
        optional.setdefault("dfu", slots[Slot.LCPU])
    supplied = set()
    for name, size in image_sizes.items():
        if name not in optional:
            raise ValueError(f"{name}: no matching optional image partition")
        part = optional[name]
        if not 0 < size <= part["size"] or part["name"] in supplied:
            raise ValueError(f"{name}: invalid or duplicate image payload")
        supplied.add(part["name"])
    if Slot.LCPU in slots and slots[Slot.LCPU]["name"] not in supplied:
        del slots[Slot.LCPU]

    table = Table(magic=MAGIC)
    entries = table.partitions
    for slot, part in slots.items():
        entries[slot] = _entry(part)
    if entries[Slot.TABLE].capacity < TABLE_SIZE:
        raise ValueError("ftab exceeds its partition")
    entries[Slot.BOOTLOADER_PONG] = entries[Slot.BOOTLOADER]
    entries[Slot.HCPU_PONG] = entries[Slot.HCPU]

    for image in table.images:
        image.length = EMPTY
    for index in range(len(table.running)):
        table.running[index] = EMPTY

    acpu_built = any(
        slot in EXTENDED_IMAGES and _acpu(part) and part["name"] in supplied
        for slot, part in slots.items()
    )
    for slot, part in slots.items():
        if slot in EXTENDED_IMAGES:
            if part["name"] not in supplied and not (acpu_built and "rom_index" in part):
                continue
        elif slot in (*RUNNING_IMAGES, Slot.LCPU):
            table.running[image_index(slot)] = entries[Slot.TABLE].base + image_offset(slot)
        else:
            continue
        image = table.images[image_index(slot)]
        image.length = part["size"]
        image.block_size = BLOCK_SIZE
        image.flags = AUTO
    table.images[image_index(Slot.HCPU_PONG)] = table.images[image_index(Slot.HCPU)]
    return bytes(table)


def encode_ftab(ptab: dict, image_sizes: dict[str, int] | None = None) -> bytes:
    """Encode a resolved PTAB and advertise supplied optional images.

    Optional images are keyed by partition name. DFU may also use the
    project name 'dfu'. An ACPU project produces one or more .rom<N>
    regions, all of which belong to the same build.
    """
    return _encode(partition_slots(ptab), image_sizes or {})


def generate_ftab_binary(ptab: dict, images: dict[str, bytes]) -> bytes:
    """Validate the linked Cortex-M pair and any additional image payloads."""
    slots = partition_slots(ptab)
    for name, slot in (("bootloader", Slot.BOOTLOADER), ("app", Slot.HCPU)):
        if name not in images or slot not in slots:
            raise ValueError(f"missing {name} binary or partition")
        part, raw = slots[slot], images[name]
        if not 1024 < len(raw) <= part["size"] or len(raw) % 4:
            raise ValueError(f"{name}: invalid image size {len(raw)}")
        stack, reset = struct.unpack_from("<II", raw)
        start = part["xip_base"]
        if stack % 8 or not reset & 1 or not start + 1024 <= reset < start + len(raw):
            raise ValueError(f"{name}: invalid vectors for {start:#x}")

    sizes = {name: len(images[name]) for name in images.keys() - {"bootloader", "app"}}
    return _encode(slots, sizes)


def main(ptab, output, *payloads):
    images = {}
    for payload in payloads:
        name, path = payload.split("=", 1)
        if name in images:
            raise ValueError(f"{name}: duplicate image payload")
        images[name] = Path(path).read_bytes()
    Path(output).write_bytes(generate_ftab_binary(json.loads(ptab), images))


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except (OSError, ValueError, KeyError, struct.error) as exc:
        sys.exit(f"ftab: {exc}")
