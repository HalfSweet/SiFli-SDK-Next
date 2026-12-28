# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
# Adapted from SiFli-SDK 9281c03b3, tests/test_gen_link_lds.py.

"""PTAB v3 linker address selection on SF32LB57 and SF32LB58."""

import unittest
from pathlib import Path

from components.ptab import model as ptab
from components.ptab.link import compute_link_defines, select_exec_addr

MB = 1024 * 1024
ACPU_PARTITION_SIZE = 0x00040000
ACPU_RAM_DATA_OFFSET = 0x0006FC00
ACPU_RAM_DATA_SIZE = 0x0000FC00


def _make_57_ptab(with_acpu_ram_data: bool = True) -> "ptab.PtabV3":
    """SF32LB57 v3 ptab with an HCPU app and an ACPU app in NOR.

    The ACPU image executes from psram1 (SBUS view for ACPU) and keeps its
    writable data in ``acpu_ram_data`` when present.
    """
    partitions = [
        {
            "name": "hcpu_flash_code",
            "type": "app",
            "subtype": "factory",
            "region": "mpi3",
            "offset": 0x00020000,
            "size": 0x00300000,
            "core": "HCPU",
        },
        {
            "name": "acpu",
            "type": "app",
            "subtype": "factory",
            "region": "mpi3",
            "offset": 0x00720000,
            "size": ACPU_PARTITION_SIZE,
            "core": "ACPU",
            "aliases": ["ACPU_CODE_LOAD_REGION1"],
            "exec": {"region": "psram1", "offset": 0},
        },
    ]
    if with_acpu_ram_data:
        partitions.append(
            {
                "name": "acpu_ram_data",
                "type": "data",
                "subtype": "ram",
                "region": "hpsys_ram",
                "offset": ACPU_RAM_DATA_OFFSET,
                "size": ACPU_RAM_DATA_SIZE,
                "core": "ACPU",
                "aliases": ["ACPU_RAM_DATA"],
            }
        )

    data = {
        "version": 3,
        "chip": "SF32LB57X",
        "memory": [
            {"mpi": "mpi1", "type": "psram", "size": 4 * MB},
            {"mpi": "mpi3", "type": "nor", "size": 16 * MB},
        ],
        "partitions": partitions,
    }
    return ptab.PtabV3("<in-memory>", data)


class ExecAddressSelectionTests(unittest.TestCase):
    def test_acpu_uses_sbus_for_nor(self) -> None:
        self.assertEqual(
            select_exec_addr("nor", 0x62000000, 0x12000000, "ACPU"),
            0x62000000,
        )

    def test_hcpu_uses_cbus_for_nor(self) -> None:
        self.assertEqual(
            select_exec_addr("nor", 0x62000000, 0x12000000, "HCPU"),
            0x12000000,
        )


class ComputeLinkDefinesTests(unittest.TestCase):
    def test_acpu_ram_window_uses_acpu_ram_data(self) -> None:
        ptab_obj = _make_57_ptab()
        defines = compute_link_defines(ptab_obj, "acpu", "ACPU")

        self.assertEqual(defines["__RAM_BASE"], 0x2006FC00)
        self.assertEqual(defines["__RAM_SIZE"], ACPU_RAM_DATA_SIZE)

        # The ROM window must be the SBUS view, not the CBUS/XIP alias.
        chip_config = ptab_obj.get_chip_config()
        sbus, cbus = ptab.resolve_region_address("psram1", 0, chip_config, core="ACPU")
        self.assertEqual(defines["__ROM_BASE"], sbus)
        self.assertNotEqual(defines["__ROM_BASE"], cbus)

    def test_acpu_without_ram_window_falls_back_to_exec(self) -> None:
        ptab_obj = _make_57_ptab(with_acpu_ram_data=False)
        defines = compute_link_defines(ptab_obj, "acpu", "ACPU")

        # Without a dedicated ACPU RAM partition the data window follows the
        # execution window, as the legacy linker scripts did.
        self.assertEqual(defines["__RAM_BASE"], defines["__ROM_BASE"])
        self.assertEqual(defines["__RAM_SIZE"], ACPU_PARTITION_SIZE)


def _make_58_ptab_in_place_ext_image() -> "ptab.PtabV3":
    """SF32LB58 v3 ptab whose second ACPU image executes in place from NOR.

    The extra image binds '.rom2' but has no exec descriptor, so its storage
    window is also its execution window.
    """
    data = {
        "version": 3,
        "chip": "SF32LB58X",
        "memory": [{"mpi": "mpi4", "type": "nor", "size": 128 * MB}],
        "partitions": [
            {
                "name": "hcpu_flash_code",
                "type": "app",
                "subtype": "factory",
                "region": "mpi4",
                "offset": 0x00000000,
                "size": 0x00400000,
                "core": "HCPU",
                "exec": {"region": "psram1", "offset": 0},
            },
            {
                "name": "acpu",
                "type": "app",
                "subtype": "factory",
                "region": "mpi4",
                "offset": 0x00E00000,
                "size": 0x0007C000,
                "core": "ACPU",
                "aliases": ["ACPU_CODE_LOAD_REGION1"],
                "exec": {"region": "psram1", "offset": 0},
            },
            {
                "name": "acpu2",
                "type": "app",
                "subtype": "factory",
                "region": "mpi4",
                "offset": 0x00E7C000,
                "size": 0x00100000,
                "core": "ACPU",
                "sections": [{"section": ".rom2"}],
            },
        ],
    }
    return ptab.PtabV3("<in-memory>", data)


class AcpuInPlaceExtImageLinkTests(unittest.TestCase):
    """An extra ACPU image without exec links at its NOR storage window."""

    def test_ext_image_keeps_its_link_region(self) -> None:
        defines = compute_link_defines(_make_58_ptab_in_place_ext_image(), "acpu", "ACPU")
        regions = defines["ACPU_EXT_CODE_REGIONS"]
        # mpi4 0x68000000 + 0x00E7C000 in the SBUS view, the address the ACPU
        # fetches from and gen_ftab.py copies to.
        self.assertEqual(
            [(region["index"], region["base"]) for region in regions],
            [(2, 0x68E7C000)],
        )


class BoardLinkTests(unittest.TestCase):
    """Compare with the SF32LB52/56/57/58 linker windows in SiFli-SDK 9281c03b3."""

    def test_default_controller_and_application_windows(self):
        boards = Path(__file__).parent / "fixtures" / "ptab"
        cases = [
            ("sf32lb52-nano_a128r16", 0x7FC00, 0, 0x400000, 0x3000, 0x5C00),
            ("sf32lb56-lcd_a128r12n1", 0xC3C00, 0x4000, 0x3FC000, 0xF000, 0x17C00),
            ("sf32lb58-lcd_a128r32n1_qspi", 0x1FAC00, 0x4C00, 0x3FC000, 0x3E800, 0xDFC00),
        ]
        for board, hp_size, ro_size, lp_code, lp_size, lp_data_size in cases:
            with self.subTest(board=board):
                table = ptab.load_ptab(boards / f"{board}.yaml")
                for name in ("main", "dfu"):
                    hp = compute_link_defines(table, name, "HCPU")
                    self.assertEqual(hp["__RAM_BASE"], 0x20000000)
                    self.assertEqual(hp["__RAM_SIZE"], hp_size)
                    self.assertEqual(hp["__ROM_EX_BASE"], 0x20000000 + hp_size)
                    self.assertEqual(hp["__ROM_EX_SIZE"], ro_size)
                lp = compute_link_defines(table, "lcpu", "LCPU")
                self.assertEqual(lp["__ROM_BASE"], lp_code)
                self.assertEqual(lp["__ROM_SIZE"], lp_size)
                self.assertEqual(lp["__RAM_BASE"], 0x20000000 + lp_code)
                self.assertEqual(lp["__RAM_SIZE"], lp_data_size)
        lp = compute_link_defines(_make_57_ptab(), "lcpu", "LCPU")
        self.assertEqual((lp["__ROM_BASE"], lp["__ROM_SIZE"]), (0x00400000, 0x3000))
        self.assertEqual((lp["__RAM_BASE"], lp["__RAM_SIZE"]), (0x20400000, 0x5C00))

    def test_sip_psram_windows(self):
        board = Path(__file__).parent / "fixtures" / "ptab" / "sf32lb56-lcd_n16r12n1.yaml"
        windows = compute_link_defines(ptab.load_ptab(board), "main", "HCPU")
        self.assertEqual((windows["__PSRAM_BASE"], windows["__PSRAM_SIZE"]), (0x60000000, 8 * MB))
        self.assertEqual((windows["__PSRAM2_BASE"], windows["__PSRAM2_SIZE"]), (0x60800000, 4 * MB))

    def test_database_cannot_supply_an_executable_image(self):
        board = Path(__file__).parent / "fixtures" / "ptab" / "sf32lb56-lcd_n16r12n1.yaml"
        base = ptab.load_ptab(board)
        data = {
            "version": 3,
            "chip": base.chip,
            "memory": base.memory,
            "partitions": [p for p in base.partitions if p.get("subtype") != "dfu"],
        }
        table = ptab.PtabV3("<in-memory>", data)
        self.assertTrue(any(p["name"] == "dfu" for p in table.partitions))
        for name in ("dfu", "ble"):
            with (
                self.subTest(database=name),
                self.assertRaisesRegex(ValueError, "execution window"),
            ):
                compute_link_defines(table, name, "HCPU")

    def test_resource_selectors(self):
        resource = {
            "type": "app",
            "subtype": "ex",
            "name": "assets",
            "region": "mpi3",
            "offset": "8MB",
            "size": "512KB",
            "sections": [{"object": "*logo.o", "section": ".rodata*"}],
        }
        base = _make_57_ptab()
        data = {
            "version": 3,
            "chip": base.chip,
            "memory": base.memory,
            "partitions": [*base.partitions, resource],
        }
        table = ptab.PtabV3("<in-memory>", data)
        [assets] = compute_link_defines(table, "main", "HCPU")["INT_RES_PARTS"]
        self.assertEqual((assets["base"], assets["size"]), (0x14800000, 0x80000))
        self.assertEqual(assets["selectors_gnu"], ["*(.ASSETS*)", "*logo(.rodata*)"])
        self.assertEqual(assets["selectors_keil"], ["*.o (.ASSETS*)", "logo.o (.rodata*)"])
        self.assertEqual(compute_link_defines(table, "acpu", "ACPU")["INT_RES_PARTS"], [])
        resource["name"] = "ram"
        with self.assertRaisesRegex(ValueError, "reserved"):
            compute_link_defines(ptab.PtabV3("<in-memory>", data), "main", "HCPU")


if __name__ == "__main__":
    unittest.main()
