# Copyright (c) 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""PTAB v3 layering, declarative inputs, and Bazel configuration dependencies."""

import copy
import tempfile
import unittest
from pathlib import Path

from components.ptab.model import PtabV3, get_partition_selectors_v3, parse_size
from components.ptab.overlay import build_effective_ptab_v3, merge_ptab_v3
from components.ptab.project import product_table
from components.silicon_schema.model import SiliconSchema
from tools.config import ROOT, Resolver, validate
from tools.resources import ConfigError
from tools.yaml_io import read_yaml

BOARD = ROOT / "components/boards/sf32lb57-lcd"
BASE = BOARD / "ptab.yaml"


class OverlayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.board = Resolver().profile("sf32lb57-lcd")
        cls.db = SiliconSchema(cls.board["model"])

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.project = Path(folder.name).resolve()
        self.inputs = set()

    def write(self, name, content):
        path = self.project / name
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_text(content, encoding="utf-8")
        return path

    def resolve(self):
        folder = ROOT / "components/boards/sf32lb57-lcd"
        return product_table(self.project, folder, self.board, self.db, self.inputs, validate)

    def test_watch_missing_candidates_then_apply_all_layers(self):
        initial = self.resolve()
        self.assertEqual(initial["overlays"], [])
        self.assertEqual(initial["partitions"]["main"]["size"], 7 << 20)
        self.assertIn(BASE, self.inputs)
        files = []
        for directory, size in (("", "6MB"), ("sf32lb57x", "5 MB"), ("sf32lb57-lcd", "4096k")):
            for filename in ("ptab.yaml", "ptab.overlay.yaml"):
                self.assertIn(self.project / directory / filename, self.inputs)
            path = self.write(
                Path(directory) / "ptab.overlay.yaml",
                f"partitions: [{{name: main, size: {size}}}]\n",
            )
            files.append(path.relative_to(self.project).as_posix())
            plan = self.resolve()
            self.assertEqual(plan["overlays"], files)
            self.assertEqual(plan["partitions"]["main"]["size"], parse_size(size))

    def test_replacements_are_exclusive_and_most_specific_wins(self):
        for directory in ("", "sf32lb57x", "sf32lb57-lcd"):
            path = self.write(
                Path(directory) / "ptab.yaml",
                """version: '3'
chip: SF32LB57X
memory: [{mpi: mpi2, type: nor}]
partitions:
  - {name: main, type: app, subtype: factory, region: mpi2, offset: '0x40000', size: 7M}
""",
            )
            plan = self.resolve()
            self.assertEqual(plan["source"], path.relative_to(self.project).as_posix())
            self.assertEqual(plan["chip"], self.board["part"].upper())
            self.assertEqual(plan["partitions"]["main"]["address"], 0x12040000)
        self.write("ptab.overlay.yaml", "partitions: []")
        with self.assertRaisesRegex(ConfigError, "cannot be used together"):
            self.resolve()

    def test_operation_report_defaults_and_field_merging(self):
        project = self.write(
            "ptab.overlay.yaml",
            """partitions:
  - {name: hcpu_ram_data, op: override, size: 128KB}
  - {name: main, attrs: {A: 1, B: 2}, aliases: [OLD]}
  - {name: resources, type: app, subtype: ex, region: mpi2, offset: 8MB, size: 2MB}
""",
        )
        chip = self.write(
            "sf32lb57x/ptab.overlay.yaml",
            """partitions:
  - {name: MAIN, attrs: {B: 3}, aliases: [NEW]}
  - {name: resources, sections: [{object: '*font.o', section: '.rodata*'}]}
""",
        )
        board = self.write(
            "sf32lb57-lcd/ptab.overlay.yaml",
            """partitions:
  - {name: main, core: null}
  - {name: resources, op: override, size: 4MB}
""",
        )
        doc, report = build_effective_ptab_v3(
            BASE, chip, board, project_overlay_path=project, silicon=self.db
        )
        parts = {p["name"]: p for p in PtabV3(BASE, doc, silicon=self.db).partitions}
        self.assertEqual(parts["main"]["attrs"], {"A": 1, "B": 3})
        self.assertEqual(parts["main"]["aliases"], ["NEW"])
        self.assertNotIn("core", parts["main"])
        self.assertEqual(parse_size(parts["hcpu_ram_data"]["size"]), 0x20000)
        self.assertEqual(parse_size(parts["resources"]["size"]), 0x400000)
        self.assertEqual(
            get_partition_selectors_v3(parts["resources"]),
            [{"section": ".RESOURCES*"}, {"object": "font", "section": ".rodata*"}],
        )
        self.assertEqual(
            [(item["layer"], item["kind"], item["mode"]) for item in report["operations"]],
            [
                ("project", "override", "explicit"),
                ("project", "override", "inferred"),
                ("project", "add", "inferred"),
                ("chip", "override", "inferred"),
                ("chip", "override", "inferred"),
                ("board", "override", "inferred"),
                ("board", "override", "explicit"),
            ],
        )

    def test_sip_windows_follow_each_execution_region(self):
        # Two independent 4 MiB SiP devices. Storage lives on external MPI3.
        base = {
            "version": 3,
            "chip": "SF32LB57EYBBN6",
            "memory": [{"mpi": "mpi3", "type": "nor", "size": "16MB"}],
            "partitions": [
                {
                    "name": "main",
                    "type": "app",
                    "subtype": "factory",
                    "region": "mpi3",
                    "offset": "128KB",
                    "size": "2MB",
                    "exec": {"region": "psram2", "offset": "1M"},
                }
            ],
        }
        doc, _ = merge_ptab_v3(BASE, base, [], silicon=self.db)
        windows = {
            part["name"]: (part["region"], part["offset"], part["size"])
            for part in doc["partitions"]
            if part["name"].startswith("psram_data")
        }
        self.assertEqual(
            windows, {"psram_data": ("mpi1", 0, 4 << 20), "psram_data2": ("mpi2", 3 << 20, 1 << 20)}
        )
        base["partitions"][0]["exec"]["offset"] = "3MB"
        with self.assertRaisesRegex(ValueError, "PSRAM exec reservation overflow: mpi2"):
            merge_ptab_v3(BASE, base, [], silicon=self.db)

    def test_patches_are_isolated_and_validate_only_after_merging(self):
        base = read_yaml(BASE)
        layers = [
            ("project", "a", {"partitions": [{"name": "main", "offset": "64K"}]}),
            ("board", "b", {"partitions": [{"name": "main", "offset": "256K"}]}),
        ]
        before = copy.deepcopy((base, layers))
        with self.assertRaisesRegex(ConfigError, "overlap"):
            merge_ptab_v3(BASE, base, layers[:1], silicon=self.db)
        doc, _ = merge_ptab_v3(BASE, base, layers, silicon=self.db)
        self.assertEqual(
            next(p for p in doc["partitions"] if p["name"] == "main")["offset"], "256K"
        )
        self.assertEqual((base, layers), before)

    def test_strict_validation_promotes_warnings(self):
        path = self.write(
            "ptab.overlay.yaml",
            "partitions: [{name: auxiliary, type: data, region: unknown, offset: 0, size: 4K}]",
        )
        _, report = build_effective_ptab_v3(BASE, path, silicon=self.db)
        self.assertEqual([item.severity for item in report["validation"]], ["warning"])
        with self.assertRaisesRegex(ConfigError, "unknown region"):
            build_effective_ptab_v3(BASE, path, strict_validation=True, silicon=self.db)

    def test_reject_unsupported_operations_and_incomplete_adds(self):
        for patch, reason in [
            ("{name: main, op: add}", "already exists"),
            ("{name: missing, op: override}", "not found"),
            ("{name: unused, op: add, type: data, region: mpi2}", "offset, size"),
            ("{name: main, op: remove}", "invalid op"),
            ("{name: main, exec_offset: 0}", "unsupported key"),
            ("{name: bootloader, exec: null}", "must provide 'exec"),
        ]:
            with self.subTest(patch=patch), self.assertRaisesRegex(ConfigError, reason):
                path = self.write("ptab.overlay.yaml", f"partitions: [{patch}]")
                build_effective_ptab_v3(BASE, path, silicon=self.db)

    def test_reject_invalid_configuration_before_resolving(self):
        for patch in (
            "memory: []\npartitions: []",
            "partitions: [{name: main, size: 2TB}]",
            "partitions: [{name: main, size: true}]",
            "partitions: [{name: main, size: -4}]",
            "partitions: [{name: main, size: 2KB, size: 4KB}]",
            "partitions: [{name: main, attrs: [1, 2]}]",
        ):
            with (
                self.subTest(patch=patch),
                self.assertRaisesRegex(ConfigError, "ptab.overlay.yaml"),
            ):
                self.write("ptab.overlay.yaml", patch)
                self.resolve()
