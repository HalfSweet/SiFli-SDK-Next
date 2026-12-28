"""Generate the C reader's private constants from the ROM layout."""

import sys
from ctypes import c_uint32, sizeof
from pathlib import Path

from .format import (
    AUTO,
    BLOCK_SIZE,
    MAGIC,
    RUNNING_IMAGES,
    TABLE_SIZE,
    Image,
    Partition,
    Slot,
    Table,
    image_index,
    image_offset,
)


def header() -> str:
    constants = {
        "SIZE": TABLE_SIZE,
        "MAGIC": MAGIC,
        "MAGIC_OFFSET": Table.magic.offset,
        "BLOCK_SIZE": BLOCK_SIZE,
        "AUTO": AUTO,
    }
    for slot in (Slot.TABLE, *RUNNING_IMAGES):
        constants[f"{slot.name}_PART"] = Table.partitions.offset + slot * sizeof(Partition)
    for slot in RUNNING_IMAGES:
        constants[f"{slot.name}_IMAGE"] = image_offset(slot)
        constants[f"{slot.name}_INDEX"] = Table.running.offset + image_index(slot) * sizeof(
            c_uint32
        )
    for prefix, record in (("PART", Partition), ("IMAGE", Image)):
        for field, _ in record._fields_:
            if field != "reserved":
                constants[f"{prefix}_{field.upper()}"] = getattr(record, field).offset
    lines = ["/* Generated from components/ftab/format.py. */", "#pragma once"]
    lines.extend(f"#define FTAB_{key} {value:#x}u" for key, value in constants.items())
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    Path(sys.argv[1]).write_text(header(), encoding="ascii")
