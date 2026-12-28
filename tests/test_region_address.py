# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
# Adapted from SiFli-SDK 9281c03b3, tests/test_region_address.py.

"""SBUS/CBUS views in PTAB v3 address calculations, headers and link windows."""

import re
import unittest
from pathlib import Path

from components.ptab import model as ptab
from components.ptab.header import render
from components.ptab.link import compute_link_defines, select_exec_addr


def _sf32lb58_chip_config():
    return ptab.load_chip_config("sf32lb58")


def _acpu_v3_ptab():
    """SF32LB58 v3 ptab with an ACPU factory app executing from hpsys_ram."""
    data = {
        "version": 3,
        "chip": "SF32LB58X",
        "memory": [{"mpi": "mpi4", "type": "nor", "size": 16 * 1024 * 1024}],
        "partitions": [
            {
                "name": "acpu",
                "type": "app",
                "subtype": "factory",
                "region": "mpi4",
                "offset": 0x00F60000,
                "size": 0x0007C000,
                "core": "ACPU",
                "aliases": ["ACPU_CODE_LOAD_REGION1"],
                "exec": {"region": "hpsys_ram", "offset": 0x00200000},
            },
        ],
    }
    return ptab.PtabV3("<in-memory>", data)


def _acpu_psram_v3_ptab(*, aliases=True, extra_first=False):
    """SF32LB58 v3 ptab with a primary and an extra ACPU image executing from
    PSRAM (SBUS 0x60000000, HCPU-side CBUS/XIP 0x10000000).

    aliases=False drops the legacy ACPU_CODE_LOAD_REGION<N> aliases, leaving the
    '.rom<N>' section as the only image binding; extra_first=True lists the extra
    image before the primary one.
    """
    primary = {
        "name": "acpu",
        "type": "app",
        "subtype": "factory",
        "region": "mpi4",
        "offset": 0x00F60000,
        "size": 0x00040000,
        "core": "ACPU",
        "aliases": ["ACPU_CODE_LOAD_REGION1"],
        "exec": {"region": "psram1", "offset": 0x00020000},
    }
    extra = {
        "name": "acpu2",
        "type": "app",
        "subtype": "factory",
        "region": "mpi4",
        "offset": 0x00FA0000,
        "size": 0x00040000,
        "core": "ACPU",
        "aliases": ["ACPU_CODE_LOAD_REGION2"],
        "exec": {"region": "psram1", "offset": 0x00400000},
        "sections": [{"section": ".rom2"}],
    }
    if not aliases:
        primary.pop("aliases")
        extra.pop("aliases")
    partitions = [extra, primary] if extra_first else [primary, extra]
    data = {
        "version": 3,
        "chip": "SF32LB58X",
        "memory": [{"mpi": "mpi4", "type": "nor", "size": 16 * 1024 * 1024}],
        "partitions": partitions,
    }
    return ptab.PtabV3("<in-memory>", data)


def _parse_macros(body: str) -> dict[str, str]:
    """Extract {name: value} from `#define name value` lines in ptab.h."""
    macros: dict[str, str] = {}
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("#define"):
            parts = line.split(None, 2)
            if len(parts) == 3:
                macros[parts[1]] = parts[2]
    return macros


def _sf32lb52_boot_hcpu_ptab():
    """SF32LB52 v3 ptab with a bootloader (NAND storage, RAM exec) and an
    HCPU factory app (NAND storage, PSRAM exec) named `hcpu_flash_code`."""
    data = {
        "version": 3,
        "chip": "SF32LB52X",
        "memory": [{"mpi": "mpi2", "type": "nand", "size": 16 * 1024 * 1024}],
        "partitions": [
            {
                "name": "flash_table",
                "type": "ftab",
                "region": "mpi2",
                "offset": 0,
                "size": 0x20000,
            },
            {
                "name": "bootloader",
                "type": "bootloader",
                "region": "mpi2",
                "offset": 0x80000,
                "size": 0x10000,
                "core": "HCPU",
                "exec": {"region": "hpsys_ram", "offset": 0x20000},
            },
            {
                "name": "hcpu_flash_code",
                "type": "app",
                "subtype": "factory",
                "region": "mpi2",
                "offset": 0xA0000,
                "size": 0x100000,
                "core": "HCPU",
                "exec": {"region": "psram1", "offset": 0},
            },
        ],
    }
    return ptab.PtabV3("<in-memory>", data)


class ConvertToCbusAddrTests(unittest.TestCase):
    def test_sf32lb58_acpu_ram_is_zero_based(self) -> None:
        # 0x20200000 (HCPU/SBUS) <-> 0x00000000 (ACPU CBUS)
        self.assertEqual(
            ptab.convert_to_cbus_addr(0x20200000, 0x00200000, "ACPU", series="sf32lb58"),
            (0x00000000, 0x00000000),
        )
        self.assertEqual(
            ptab.convert_to_cbus_addr(0x20200004, 0x00200004, "ACPU", series="sf32lb58"),
            (0x00000004, 0x00000004),
        )

    def test_sf32lb58_non_acpu_ram_is_unchanged(self) -> None:
        self.assertEqual(
            ptab.convert_to_cbus_addr(0x20200000, 0x00200000, "HCPU", series="sf32lb58"),
            (0x20200000, 0x00200000),
        )
        self.assertEqual(
            ptab.convert_to_cbus_addr(0x20200000, 0x00200000, None, series="sf32lb58"),
            (0x20200000, 0x00200000),
        )

    def test_sf32lb58_high_address_range_shifts_to_cbus(self) -> None:
        # 0x60000000-0x6FFFFFFF (HCPU view) -> -0x50000000
        self.assertEqual(
            ptab.convert_to_cbus_addr(0x68000000, 0, "HCPU", series="sf32lb58"),
            (0x18000000, 0),
        )

    def test_other_series_acpu_ram_unchanged(self) -> None:
        for series in ("sf32lb52", "sf32lb55", "sf32lb56", "sf32lb57"):
            self.assertEqual(
                ptab.convert_to_cbus_addr(0x20200000, 0x00200000, "ACPU", series=series),
                (0x20200000, 0x00200000),
                f"series={series} should not remap ACPU RAM",
            )


class ResolveRegionAddressTests(unittest.TestCase):
    def test_sf32lb58_acpu_hpsys_ram_cbus_is_zero_based(self) -> None:
        chip_config = _sf32lb58_chip_config()
        sbus, cbus = ptab.resolve_region_address("hpsys_ram", 0x00200000, chip_config, core="ACPU")
        self.assertEqual((sbus, cbus), (0x20200000, 0x00000000))

    def test_sf32lb58_hcpu_hpsys_ram_cbus_equals_sbus(self) -> None:
        chip_config = _sf32lb58_chip_config()
        sbus, cbus = ptab.resolve_region_address("hpsys_ram", 0x00200000, chip_config, core="HCPU")
        self.assertEqual((sbus, cbus), (0x20200000, 0x20200000))


class PtabV3AcpuHeaderMacroTests(unittest.TestCase):
    def test_acpu_exec_macros_use_sbus_view(self) -> None:
        ptab_obj = _acpu_v3_ptab()
        body = render(ptab_obj, "acpu", "ACPU")
        macros = _parse_macros(body)

        # ACPU exec macros use the shared SBUS view (0x20200000), NOT ACPU's
        # local 0-based CBUS view. ACPU passes ACPU_CODE_REGION<N>_EXEC_START_ADDR
        # to HCPU, so the address must be valid in HCPU's view.
        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_SBUS_START_ADDR"), "(0x20200000)")
        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_START_ADDR"), "(0x20200000)")
        # Legacy aliases used by ACPU link scripts.
        self.assertEqual(
            macros.get("ACPU_CODE_REGION1_SBUS_START_ADDR"),
            "(ACPU_CODE_REGION1_EXEC_SBUS_START_ADDR)",
        )
        self.assertEqual(
            macros.get("ACPU_CODE_REGION1_START_ADDR"),
            "(ACPU_CODE_REGION1_EXEC_START_ADDR)",
        )
        # Storage macros come from the per-partition pass.
        self.assertIn("ACPU_START_ADDR", macros)
        self.assertIn("ACPU_CODE_LOAD_REGION1_START_ADDR", macros)


class PtabV3BootAndHcpuMacroTests(unittest.TestCase):
    def test_dfu_and_fal_table(self):
        """Board-level FAL and code-window checks from tools/build/ptab_v3_regression.py."""
        path = Path(__file__).parent / "fixtures" / "ptab" / "sf32lb52-lcd_a128r16.yaml"
        table = ptab.load_ptab(path)
        body = render(table, "dfu")
        macros = _parse_macros(body)
        self.assertEqual(macros["CODE_START_ADDR"], "(0x10000000)")
        self.assertEqual(macros["CODE_SIZE"], "(0x00080000)")
        self.assertEqual(macros["DFU_FLASH_CODE_MEM_TYPE"], "HAL_MEM_TYPE_NAND_FLASH")
        self.assertEqual(macros["FLASH_BOOT_LOADER_SIZE"], "(0x00010000)")
        self.assertEqual(macros["FLASH_BOOT_LOADER_EXEC_SIZE"], "(0x00020000)")
        self.assertEqual(macros["KVDB_BLE_REGION_OFFSET"], "(0x00CA4000)")
        self.assertEqual(macros["AUTO_FLASH_MAC_ADDRESS"], "(0x62000000)")
        self.assertIn("FAL_PART_TABLE", macros)
        entries = re.findall(
            r'\{FAL_PART_MAGIC_WORD,\s*"([^"]+)",\s*(\w+),\s*(0x\w+),\s*(0x\w+),\s*0\}',
            body,
        )
        self.assertEqual(
            [(name, dev, int(offset, 16), int(size, 16)) for name, dev, offset, size in entries],
            [
                ("hcpu_flash_code", "NOR_FLASH2_DEV_NAME", 0xA0000, 0x400000),
                ("dfu_flash_code", "NOR_FLASH2_DEV_NAME", 0x4A0000, 0x80000),
                ("fs_region", "NOR_FLASH2_DEV_NAME", 0x8A0000, 0x400000),
                ("dfu", "NOR_FLASH2_DEV_NAME", 0xCA0000, 0x4000),
                ("ble", "NOR_FLASH2_DEV_NAME", 0xCA4000, 0x4000),
            ],
        )

    def test_flash_boot_loader_storage_and_exec_macros(self) -> None:
        ptab_obj = _sf32lb52_boot_hcpu_ptab()
        chip_config = ptab_obj.get_chip_config()
        body = render(ptab_obj, "bootloader", "HCPU")
        macros = _parse_macros(body)

        # FLASH_BOOT_LOADER_* is the bootloader's STORAGE macro (== BOOTLOADER_*).
        bl_sbus, _ = ptab.resolve_region_address("mpi2", 0x80000, chip_config, core="HCPU")
        self.assertEqual(macros.get("FLASH_BOOT_LOADER_START_ADDR"), f"(0x{bl_sbus:08X})")
        self.assertEqual(
            macros.get("FLASH_BOOT_LOADER_START_ADDR"), macros.get("BOOTLOADER_START_ADDR")
        )
        self.assertEqual(macros.get("FLASH_BOOT_LOADER_OFFSET"), "(0x00080000)")

        # FLASH_BOOT_LOADER_EXEC_* is the execution (RAM) address.
        exec_sbus, _ = ptab.resolve_region_address("hpsys_ram", 0x20000, chip_config, core="HCPU")
        self.assertEqual(macros.get("FLASH_BOOT_LOADER_EXEC_START_ADDR"), f"(0x{exec_sbus:08X})")
        self.assertNotEqual(
            macros.get("FLASH_BOOT_LOADER_EXEC_START_ADDR"),
            macros.get("FLASH_BOOT_LOADER_START_ADDR"),
        )

    def test_hcpu_flash_code_storage_and_exec_macros(self) -> None:
        ptab_obj = _sf32lb52_boot_hcpu_ptab()
        chip_config = ptab_obj.get_chip_config()
        body = render(ptab_obj, "main", "HCPU")
        macros = _parse_macros(body)

        # HCPU_FLASH_CODE_START_ADDR is the storage/download (NAND SBUS) address.
        hcpu_sbus, _ = ptab.resolve_region_address("mpi2", 0xA0000, chip_config, core="HCPU")
        self.assertEqual(macros.get("HCPU_FLASH_CODE_START_ADDR"), f"(0x{hcpu_sbus:08X})")
        self.assertEqual(macros.get("HCPU_FLASH_CODE_OFFSET"), "(0x000A0000)")

        # HCPU_FLASH_CODE_EXEC_START_ADDR is the execution (PSRAM XIP) address.
        _, psram_cbus = ptab.resolve_region_address("psram1", 0, chip_config, core="HCPU")
        self.assertEqual(macros.get("HCPU_FLASH_CODE_EXEC_START_ADDR"), f"(0x{psram_cbus:08X})")
        self.assertNotEqual(
            macros.get("HCPU_FLASH_CODE_EXEC_START_ADDR"),
            macros.get("HCPU_FLASH_CODE_START_ADDR"),
        )


class PtabV3AcpuPsramMacroTests(unittest.TestCase):
    def test_acpu_psram_exec_macros_use_sbus_view(self) -> None:
        ptab_obj = _acpu_psram_v3_ptab()
        body = render(ptab_obj, "acpu", "ACPU")
        macros = _parse_macros(body)

        # PSRAM: SBUS 0x60000000 + offset, HCPU-side CBUS/XIP 0x10000000 + offset.
        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_SBUS_START_ADDR"), "(0x60020000)")
        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_START_ADDR"), "(0x60020000)")
        self.assertEqual(macros.get("ACPU_CODE_REGION2_EXEC_START_ADDR"), "(0x60400000)")
        self.assertEqual(
            macros.get("ACPU_CODE_REGION1_START_ADDR"),
            "(ACPU_CODE_REGION1_EXEC_START_ADDR)",
        )

    def test_acpu_psram_code_start_addr_uses_sbus(self) -> None:
        ptab_obj = _acpu_psram_v3_ptab()
        body = render(ptab_obj, "acpu", "ACPU")
        macros = _parse_macros(body)
        self.assertEqual(macros.get("CODE_START_ADDR"), "(0x60020000)")

    def test_acpu_extra_image_without_alias_gets_region_macros(self) -> None:
        # The '.rom<N>' section alone must bind the image to its region number;
        # the legacy ACPU_CODE_LOAD_REGION<N> alias is optional.
        ptab_obj = _acpu_psram_v3_ptab(aliases=False)
        body = render(ptab_obj, "acpu", "ACPU")
        macros = _parse_macros(body)

        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_START_ADDR"), "(0x60020000)")
        self.assertEqual(macros.get("ACPU_CODE_REGION2_EXEC_START_ADDR"), "(0x60400000)")

    def test_acpu_region_numbering_is_order_independent(self) -> None:
        # Listing the extra image first must not let it claim region 1.
        ptab_obj = _acpu_psram_v3_ptab(aliases=False, extra_first=True)
        body = render(ptab_obj, "acpu", "ACPU")
        macros = _parse_macros(body)

        self.assertEqual(macros.get("ACPU_CODE_REGION1_EXEC_START_ADDR"), "(0x60020000)")
        self.assertEqual(macros.get("ACPU_CODE_REGION2_EXEC_START_ADDR"), "(0x60400000)")


class ExecAddressSelectionTests(unittest.TestCase):
    def test_acpu_psram_and_nor_exec_use_sbus(self) -> None:
        for mem_type in ("psram", "nor"):
            for core in ("ACPU", "acpu"):
                self.assertEqual(
                    select_exec_addr(mem_type, 0x60000000, 0x10000000, core),
                    0x60000000,
                    f"{mem_type} on {core}",
                )

    def test_non_acpu_psram_exec_keeps_cbus(self) -> None:
        for core in ("HCPU", "LCPU", "hcpu", None, ""):
            self.assertEqual(
                select_exec_addr("psram", 0x60000000, 0x10000000, core),
                0x10000000,
                f"core={core}",
            )

    def test_ram_and_nand_exec_use_sbus_for_all_cores(self) -> None:
        for mem_type, sbus_addr in (("ram", 0x20200000), ("nand", 0x60000000)):
            for core in ("ACPU", "HCPU", "LCPU", None):
                self.assertEqual(
                    select_exec_addr(mem_type, sbus_addr, 0x10020000, core),
                    sbus_addr,
                    f"{mem_type} on {core}",
                )


class ComputeLinkDefinesAcpuTests(unittest.TestCase):
    def test_acpu_psram_link_base_uses_sbus(self) -> None:
        out = compute_link_defines(_acpu_psram_v3_ptab(), "acpu", "ACPU")
        self.assertEqual(out["__ROM_BASE"], 0x60020000)
        self.assertEqual(out["__ROM_SIZE"], 0x00040000)
        self.assertEqual(
            [(e["memory"], e["base"]) for e in out["ACPU_EXT_CODE_REGIONS"]],
            [("ACPU_ROM2", 0x60400000)],
        )

    def test_hcpu_psram_link_base_keeps_cbus(self) -> None:
        out = compute_link_defines(_sf32lb52_boot_hcpu_ptab(), "main", "HCPU")
        self.assertEqual(out["__ROM_BASE"], 0x10000000)


if __name__ == "__main__":
    unittest.main()
