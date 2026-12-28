# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
# Adapted from SiFli-SDK 9281c03b3, tests/sdk_env/test_ptab_ext.py.

"""PTAB v3 usage calculations and SDK command registration."""

import json
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

import sdk
from components.ptab.resolve import resolve_partition
from components.ptab.usage import usage_data
from components.ptab.validate import ValidationError
from tools.yaml_io import read_yaml

FIXTURES = Path(__file__).parent / "fixtures/ptab"


class UsageTests(unittest.TestCase):
    def report(self, *parts):
        config = {
            "memory_info": {
                "mpi1": {"type": "psram", "size": 0x400, "sip": True},
                "mpi2": {"type": "nand", "size": 0x800, "sip": False},
            },
            "mpi": {
                "mpi1": {"base": {"offset": 0x60000000}, "xip": {"offset": 0x10000000}},
                "mpi2": {"base": {"offset": 0x62000000}, "xip": {"offset": 0x12000000}},
            },
        }
        table = {
            "chip": "SF32LB52X",
            "series": "sf32lb52",
            "partitions": {p["name"]: resolve_partition(p, config) for p in parts},
        }
        return usage_data(table, config, [ValidationError("sample", "warning")])

    def test_usage_model_counts_storage_exec_gaps_and_overlaps(self):
        usage = self.report(
            {
                "name": "hcpu_flash_code",
                "type": "app",
                "subtype": "factory",
                "core": "HCPU",
                "region": "mpi2",
                "offset": 0x100,
                "size": 0x100,
                "exec": {"region": "psram1", "offset": 0},
            },
            {
                "name": "fs_region",
                "type": "data",
                "subtype": "filesystem",
                "region": "mpi2",
                "offset": 0x300,
                "size": 0x100,
            },
            {
                "name": "overlap_region",
                "type": "data",
                "subtype": "raw",
                "region": "mpi2",
                "offset": 0x380,
                "size": 0x80,
            },
        )
        (only,) = [
            e for e in usage["partitions"] if e["kind"] == "exec" and e["name"] == "hcpu_flash_code"
        ]
        self.assertEqual(only["region"], "psram1")
        self.assertEqual(only["source_region"], "psram1")
        self.assertEqual(only["address"], 0x10000000)
        regions = {r["name"]: r for r in usage["regions"]}
        self.assertEqual(regions["mpi2"]["used_bytes"], 0x200)
        self.assertEqual(regions["mpi2"]["free_bytes"], 0x600)
        self.assertEqual(regions["mpi2"]["overlap_count"], 1)
        self.assertEqual(regions["psram1"]["used_bytes"], 0x100)
        self.assertEqual(regions["psram1"]["memory_type"], "psram")
        gaps = [(g["offset"], g["end_offset"]) for g in usage["gaps"] if g["region"] == "mpi2"]
        self.assertEqual(gaps, [(0, 0x100), (0x200, 0x300), (0x400, 0x800)])
        self.assertEqual(len(usage["overlaps"]), 1)
        self.assertEqual(usage["overlaps"][0]["entries"], ["fs_region", "overlap_region"])
        self.assertEqual(usage["validation"]["warnings"], 1)
        self.assertEqual(usage["metadata"]["chip"], "SF32LB52X")
        self.assertEqual(usage["metadata"]["chip_dir"], "sf32lb52x")

    def test_usage_model_groups_psram_mpi_aliases(self):
        report = self.report(
            {
                "name": "psram_alias",
                "type": "data",
                "region": "mpi1",
                "offset": 0x200,
                "size": 0x100,
            }
        )
        self.assertEqual(report["regions"][0]["name"], "psram1")
        self.assertEqual(report["partitions"][0]["region"], "psram1")
        self.assertEqual(report["partitions"][0]["source_region"], "mpi1")
        self.assertEqual(report["regions"][0]["used_bytes"], 0x100)

    def test_usage_model_allows_unknown_capacity_regions(self):
        # SF32LB52 has a default LPSYS partition with no size in SiliconSchema.
        report = self.report(
            {"name": "custom", "type": "data", "region": "lpsys_ram", "offset": 0, "size": 0x100}
        )
        region = report["regions"][0]
        self.assertEqual(region["name"], "lpsys_ram")
        self.assertIsNone(region["total_bytes"])
        self.assertIsNone(region["free_bytes"])
        self.assertEqual(region["used_bytes"], 0x100)


class CliTests(unittest.TestCase):
    def setUp(self):
        self.enterContext(patch("tools.project.Product.selected_target", return_value=None))

    def invoke(self, *args, code=0):
        out, err = StringIO(), StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            status = sdk.main(["ptab", *map(str, args)])
        self.assertEqual(status, code, err.getvalue())
        return out.getvalue()

    def test_register_adds_ptab_group_and_commands(self):
        cli, report, _ = sdk.init_cli(["--help"])
        self.assertIn("ptab (builtin)", report.loaded)
        self.assertIn("usage", cli.commands["ptab"].commands)
        self.assertIn("export", cli.commands["ptab"].commands)

    def test_usage_json_is_machine_readable_stdout(self):
        report = json.loads(self.invoke("usage", "sf32lb57_lcd_flash", "--format", "json"))
        self.assertEqual(report["schema_version"], 1)
        self.assertIn("regions", report)
        self.assertIn("partitions", report)
        self.assertTrue(report["metadata"]["uses_overlay"])
        self.assertEqual(report["metadata"]["board"], "sf32lb57-lcd")

    def test_layout_and_table_outputs_include_expected_sections(self):
        for style in ["layout", "table"]:
            text = self.invoke(
                "usage", "--file", FIXTURES / "sf32lb52-lcd_a128r16.yaml", "-f", style
            )
            self.assertEqual("Memory Layout" in text, style == "layout")
            self.assertIn("Region Summary", text)
            self.assertIn("Partition Usage", text)

    def test_export_round_trip_includes_overlays_and_inferred_partitions(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ptab.yaml"
            self.assertEqual(self.invoke("export", "sf32lb57_lcd_flash", "-o", path), "")
            self.assertEqual(self.invoke("export", "sf32lb57_lcd_flash"), path.read_text())
            parts = {p["name"]: p for p in read_yaml(path)["partitions"]}
            self.assertIn("flash_table", parts)
            self.assertEqual(parts["hcpu_ram_data"]["offset"], 0x20000)
            from_yaml = json.loads(self.invoke("usage", "--file", path, "--json", "--strict"))
            from_plan = json.loads(self.invoke("usage", "sf32lb57_lcd_flash", "--json"))
            for key in ("partitions", "regions", "gaps", "overlaps"):
                self.assertEqual(from_yaml[key], from_plan[key])

    def test_invalid_input_is_rejected(self):
        self.invoke("export", "bare", code=1)
        self.invoke("usage", "sf32lb57_lcd_flash", "--mode", "sram", code=1)
        self.invoke(
            "export", "--mode", "xip", "--file", FIXTURES / "sf32lb52-lcd_a128r16.yaml", code=2
        )
        self.invoke(
            "usage", "sf32lb57_lcd_flash", "--file", FIXTURES / "sf32lb52-lcd_a128r16.yaml", code=2
        )
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ptab.yaml"
            path.write_text("version: 2\nchip: sf32lb57\npartitions: []\n")
            self.invoke("usage", "--file", path, code=1)

    def test_board_default_and_explicit_xip_use_the_same_partition_table(self):
        self.assertEqual(
            self.invoke("export", "sf32lb57_lcd_lvgl", "--mode", "xip"),
            self.invoke("export", "sf32lb57_lcd_lvgl"),
        )
