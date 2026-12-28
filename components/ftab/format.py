# Copyright (c) 2025 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""SiFli ROM wire layout shared by the table writer and C reader.

The ROM uses little-endian words and 32-bit addresses regardless of host ABI.
Each image descriptor is indexed by its flash ID minus the first image slot.
"""

from ctypes import LittleEndianStructure, c_uint8, c_uint16, c_uint32, sizeof
from enum import IntEnum

MAGIC = 0x53454346
EMPTY = 0xFFFFFFFF
AUTO = 2
BLOCK_SIZE = 512


class Slot(IntEnum):
    TABLE = 0
    CALIBRATION = 1
    LCPU = 2  # DFU uses the LCPU ping slot.
    BOOTLOADER = 3
    HCPU = 4
    LCPU_PONG = 6
    BOOTLOADER_PONG = 7
    HCPU_PONG = 8
    HCPU_EXT2 = 11
    LCPU_EXT1 = 12
    LCPU_EXT2 = 13


class Partition(LittleEndianStructure):
    _pack_ = 1
    _fields_ = [
        ("base", c_uint32),
        ("capacity", c_uint32),
        ("exec_base", c_uint32),
        ("flags", c_uint32),
    ]


class Image(LittleEndianStructure):
    _pack_ = 1
    _fields_ = [
        ("length", c_uint32),
        ("block_size", c_uint16),
        ("flags", c_uint16),
        ("reserved", c_uint8 * 504),
    ]


class Table(LittleEndianStructure):
    _pack_ = 1
    _fields_ = [
        ("magic", c_uint32),
        ("partitions", Partition * 16),
        ("public_key", c_uint8 * 294),
        ("reserved", c_uint8 * 3542),
        ("images", Image * 14),
        ("running", c_uint32 * 4),
    ]


TABLE_SIZE = sizeof(Table)
RUNNING_IMAGES = (Slot.BOOTLOADER, Slot.HCPU)
EXTENDED_IMAGES = (Slot.HCPU_EXT2, Slot.LCPU_EXT1, Slot.LCPU_EXT2)


def image_index(slot: Slot) -> int:
    """The image array starts at the LCPU partition, after table and calibration."""
    return slot - Slot.LCPU


def image_offset(slot: Slot) -> int:
    return Table.images.offset + image_index(slot) * sizeof(Image)
