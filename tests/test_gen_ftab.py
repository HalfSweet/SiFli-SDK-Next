# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
# Adapted from SiFli-SDK 9281c03b3, tests/test_gen_ftab.py.

"""Check ROM-visible storage, copy addresses, capacities and image selection."""

import hashlib
import struct
import unittest
from pathlib import Path

from components.ftab.format import Slot
from components.ftab.generate import encode_ftab, generate_ftab_binary
from components.ptab import model as ptab
from components.ptab.resolve import resolve_partition, resolve_ptab

FIXTURES = Path(__file__).parent / "fixtures" / "ptab"
NOR58 = "sf32lb58-lcd_n16r64n4"
NAND56 = "sf32lb56-lcd_a128r12n1"
NOR56 = "sf32lb56-lcd_n16r12n1"


def _resolved(partitions, config):
    return {
        "version": 3,
        "series": config["series"],
        "partitions": {p["name"]: resolve_partition(p, config) for p in partitions},
    }


def _board(name):
    obj = ptab.load_ptab(FIXTURES / f"{name}.yaml")
    return obj, resolve_ptab(obj)


# Decode independently at the ROM ABI offsets to catch wire layout drift.
def _entry(blob, slot):
    return struct.unpack_from("<IIII", blob, 4 + 16 * slot)


def _descriptor(blob, slot):
    return struct.unpack_from("<IHH", blob, 0x1000 + (slot - 2) * 512)


def _running(blob, index):
    return struct.unpack_from("<I", blob, 0x2C00 + 4 * index)[0]


class GenFtabPartitionEntryTests(unittest.TestCase):
    def _check_copy_targets(self, board):
        obj, table = _board(board)
        blob = encode_ftab(table, {"dfu": 0x1000})
        for name, slot in (("hcpu_flash_code", Slot.HCPU), ("dfu_flash_code", Slot.LCPU)):
            partition = next(p for p in obj.partitions if p["name"] == name)
            target = partition["exec"]
            sbus, cbus = ptab.resolve_region_address(
                target["region"],
                ptab.parse_size(target["offset"]),
                obj.get_chip_config(),
                core=partition["core"],
            )
            self.assertEqual(_entry(blob, slot)[2], sbus)
            self.assertNotEqual(sbus, cbus)
        self.assertEqual(_entry(blob, Slot.LCPU_PONG), (0, 0, 0, 0))

    def test_nor_exec_targets_use_sbus_in_ftab(self):
        self._check_copy_targets(NOR58)

    def test_nand_exec_targets_keep_using_sbus_in_ftab(self):
        self._check_copy_targets(NAND56)

    def test_dfu_project_enables_flash_id_2_only_ping_slot(self):
        obj, table = _board(NOR58)
        part = next(p for p in obj.partitions if p["name"] == "dfu_flash_code")
        size = ptab.parse_size(part["size"])
        blob = encode_ftab(table, {"dfu": 0x8000})
        self.assertEqual(blob, encode_ftab(table, {"dfu_flash_code": size}))
        self.assertEqual(
            _entry(blob, Slot.LCPU),
            (
                ptab.get_download_addr_v3(
                    part["region"], ptab.parse_size(part["offset"]), obj.get_chip_config()
                ),
                size,
                ptab.resolve_region_address(part["exec"]["region"], 0, obj.get_chip_config())[0],
                0,
            ),
        )
        self.assertEqual(_entry(blob, Slot.LCPU_PONG), (0, 0, 0, 0))
        self.assertEqual(_descriptor(blob, 2), (size, 512, 2))
        self.assertEqual(_running(blob, 0), _entry(blob, Slot.TABLE)[0] + 0x1000)

    def test_dfu_flash_id_2_stays_disabled_without_dfu_project(self):
        _, table = _board(NOR58)
        blob = encode_ftab(table)
        self.assertEqual(_entry(blob, Slot.LCPU), (0, 0, 0, 0))
        self.assertEqual(_entry(blob, Slot.LCPU_PONG), (0, 0, 0, 0))
        self.assertEqual(_descriptor(blob, 2), (0xFFFFFFFF, 0, 0))
        self.assertEqual(_running(blob, 0), 0xFFFFFFFF)

    def test_xip_partition_without_exec_keeps_cbus(self):
        obj, table = _board(NOR56)
        part = next(p for p in obj.partitions if p["name"] == "hcpu_flash_code")
        sbus, cbus = ptab.resolve_region_address(
            part["region"],
            ptab.parse_size(part["offset"]),
            obj.get_chip_config(),
            core=part["core"],
        )
        self.assertEqual(_entry(encode_ftab(table), Slot.HCPU)[2], cbus)
        self.assertNotEqual(sbus, cbus)

    def test_bootloader_exec_uses_sbus(self):
        obj, _ = _board(NOR58)
        config = obj.get_chip_config()
        partitions = [
            {"name": "flash_table", "type": "ftab", "region": "mpi4", "offset": 0, "size": "32KB"},
            {
                "name": "bootloader",
                "type": "bootloader",
                "region": "mpi4",
                "offset": 0x20000,
                "size": 0x20000,
                "exec": {"region": "psram1", "offset": 0},
                "core": "HCPU",
            },
        ]
        blob = encode_ftab(_resolved(partitions, config))
        sbus, cbus = ptab.resolve_region_address("psram1", 0, config, core="HCPU")
        self.assertEqual(_entry(blob, Slot.BOOTLOADER)[2], sbus)
        self.assertEqual(_entry(blob, Slot.BOOTLOADER_PONG)[2], sbus)
        self.assertNotEqual(sbus, cbus)

    def test_emmc_storage_uses_sdmmc_base_and_sbus_exec_target(self):
        config = dict(ptab.load_chip_config("sf32lb58"))
        config["memory_info"] = {"sdmmc1": {"type": "emmc", "size": 64 * 1024 * 1024, "sip": False}}
        partitions = [
            {
                "name": "flash_table",
                "type": "ftab",
                "region": "sdmmc1",
                "offset": 0x1000,
                "size": "32KB",
            },
            {
                "name": "bootloader",
                "type": "bootloader",
                "region": "sdmmc1",
                "offset": 0x11000,
                "size": 0x20000,
                "exec": {"region": "hpsys_ram", "offset": 0x20000},
                "core": "HCPU",
            },
            {
                "name": "hcpu_flash_code",
                "type": "app",
                "subtype": "factory",
                "region": "sdmmc1",
                "offset": 0x401000,
                "size": 0x200000,
                "exec": {"region": "psram1", "offset": 0},
                "core": "HCPU",
            },
        ]
        blob = encode_ftab(_resolved(partitions, config))
        ftab_sbus, ftab_cbus = ptab.resolve_region_address("sdmmc1", 0x1000, config)
        img_sbus, img_cbus = ptab.resolve_region_address("sdmmc1", 0x401000, config, core="HCPU")
        exec_sbus, exec_cbus = ptab.resolve_region_address("psram1", 0, config, core="HCPU")
        self.assertEqual(ftab_sbus, 0x68001000)
        self.assertEqual(ftab_sbus, ftab_cbus)
        self.assertEqual(_entry(blob, Slot.TABLE)[0], ftab_sbus)
        self.assertEqual(_entry(blob, Slot.HCPU)[0], img_sbus)
        self.assertEqual(img_sbus, img_cbus)
        self.assertEqual(_entry(blob, Slot.HCPU)[2], exec_sbus)
        self.assertNotEqual(exec_sbus, exec_cbus)

    def test_bprt_sip_variant_uses_57_bootloader_size(self):
        # Deliberately smaller than the ROM's minimum BL2 partition capacity.
        obj = ptab.PtabV3(
            "ptab.yaml",
            {
                "version": 3,
                "chip": "SF32BPRTUN3N6",
                "memory": [{"mpi": "mpi3", "type": "nor", "size": 16 * 1024 * 1024}],
                "partitions": [
                    {
                        "name": "bootloader",
                        "type": "bootloader",
                        "region": "mpi3",
                        "offset": 0x10000,
                        "size": 0x8000,
                        "exec": {"region": "hpsys_ram", "offset": 0x20000},
                    },
                    {
                        "name": "hcpu_flash_code",
                        "type": "app",
                        "subtype": "factory",
                        "region": "mpi3",
                        "offset": 0x20000,
                        "size": 0x600000,
                        "core": "HCPU",
                    },
                ],
            },
        )
        blob = encode_ftab(resolve_ptab(obj))
        self.assertEqual(_entry(blob, Slot.BOOTLOADER)[1], 0x10000)
        self.assertEqual(_descriptor(blob, Slot.BOOTLOADER)[0], 0x8000)


class SeriesInferenceTests(unittest.TestCase):
    def test_bprt_sip_variants_resolve_to_sf32lb57x(self):
        for chip in ("SF32BPRTUN3N6", "SF32BPRTYB3N6", "sf32bprtun3n6"):
            self.assertEqual(ptab.chip_series(chip), "sf32lb57", chip)

    def test_lb57_part_number_still_resolves_to_sf32lb57x(self):
        self.assertEqual(ptab.chip_series("SF32LB575YBBN6"), "sf32lb57")


class ExtendedImageTests(unittest.TestCase):
    def test_complete_tables_against_independent_generator(self):
        # SiFli-SDK 9281c03b3 tools/build/gen_ftab.py with all optional
        # images generated from the same fixture set and CMSIS mem_map.h.
        for board, expected in (
            (
                "sf32lb52-lcd_a128r16",
                "d63b4db7d0fd1737e5dfeadd1230935aab2249e6f0f9d20cf4d0310197c28db0",
            ),
            (NOR56, "ce9575ce3d8e0aa5f316936c887abf16a76efba862dbe6c41ba09fda3aa24472"),
            (NAND56, "9545bc8302cdb71e5ba720b9574b786a64ca7857cd643bd6ff4fd02b5cbb1fca"),
            (NOR58, "b2d94d798dc61dd793e8598289b792be9a184b424074d5ee4f8578ca3bea7385"),
        ):
            with self.subTest(board=board):
                _, table = _board(board)
                sizes = {
                    p["name"]: 1024
                    for p in table["partitions"].values()
                    if p["type"] == "app"
                    and p.get("subtype") != "ex"
                    and (p.get("core", "HCPU") != "HCPU" or p.get("subtype") != "factory")
                }
                self.assertEqual(hashlib.sha256(encode_ftab(table, sizes)).hexdigest(), expected)

    def test_extended_flash_ids_are_stable_and_gated_by_the_built_project(self):
        obj, table = _board(NOR58)
        config = obj.get_chip_config()
        parts = table["partitions"]
        acpu = next(p for p in obj.partitions if p["name"] == "acpu")
        del acpu["exec"]
        secondary = dict(acpu, name="acpu2", offset=0xE80000, sections=[".rom2"])
        parts["acpu2"] = resolve_partition(secondary, config)
        parts["aux"] = resolve_partition(
            dict(acpu, name="aux", core="LCPU", offset=0xF00000), config
        )
        # app/ex carries sections of another image, never its own flash ID.
        parts["res"] = resolve_partition(dict(acpu, name="res", subtype="ex", core="HCPU"), config)
        table["order"] = list(reversed(parts))
        disabled = encode_ftab(table)
        for slot in (11, 12, 13):
            self.assertEqual(_descriptor(disabled, slot), (0xFFFFFFFF, 0, 0))
        blob = encode_ftab(table, {"acpu": 0x1000, "aux": 0x1000})
        sbus, cbus = ptab.resolve_region_address(
            acpu["region"], secondary["offset"], config, core="ACPU"
        )
        self.assertNotEqual(sbus, cbus)
        self.assertEqual(_entry(blob, 11)[2], 0x20200000)
        self.assertEqual(_entry(blob, 12)[::2], (cbus, cbus))
        self.assertEqual(_entry(blob, 13)[0], parts["aux"]["address"])
        for slot in (11, 12, 13):
            self.assertEqual(_descriptor(blob, slot), (_entry(blob, slot)[1], 512, 2))

        parts["fourth"] = dict(parts["aux"], name="fourth")
        table["order"].append("fourth")
        with self.assertRaisesRegex(ValueError, "too many extra images"):
            encode_ftab(table)

    def test_linked_payloads_enable_only_the_named_optional_images(self):
        _, table = _board(NOR58)
        parts = table["partitions"]

        def vector_image(name):
            reset = parts[name]["xip_base"] + 1025
            return struct.pack("<II", 0x20010000, reset) + bytes(1024)

        payloads = {
            "app": vector_image("hcpu_flash_code"),
            "bootloader": vector_image("bootloader"),
            "dfu": bytes(64),
        }
        blob = generate_ftab_binary(table, payloads)
        self.assertEqual(blob, encode_ftab(table, {"dfu": 64}))
        self.assertEqual(_descriptor(blob, 11), (0xFFFFFFFF, 0, 0))
        for name, raw in (
            ("acpu", b""),
            ("acpu", bytes(parts["acpu"]["size"] + 1)),
            ("dfu_flash_code", bytes(8)),
            ("unknown", bytes(4)),
        ):
            with self.subTest(name=name), self.assertRaises(ValueError):
                generate_ftab_binary(table, {**payloads, name: raw})


if __name__ == "__main__":
    unittest.main()
