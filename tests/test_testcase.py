"""Test discovery, product selection and verdicts without Bazel or a board."""

import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from xml.etree import ElementTree

from tools.config import ROOT
from tools.project import create_project

sys.path.insert(0, str(ROOT / "tools"))
from sdk_test import products
from sdk_test.errors import BackendError, DiscoveryError, HarnessError
from sdk_test.platforms import jlink_device, load_platform_features
from sdk_test.runner import RunOptions, TestRunner


class TestcaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.options = RunOptions(testsuite_root=str(self.root), out_dir=str(self.root / "out"))

    def case(self, fields=""):
        (self.root / "testcase.yaml").write_text(
            f"common:\n  project_dir: {ROOT}/examples/bare\n  tags: [quick]\n"
            "tests:\n  blink:\n    harness: console\n"
            "    harness_config: {record: [first, second]}\n" + fields,
            encoding="utf-8",
        )

    def test_plan_selects_real_products_without_bazel_or_agent(self):
        self.options.testsuite_root = str(ROOT / "examples")
        self.options.tags = ["qemu"]
        with (
            patch("sdk_test.products.bazel") as build,
            patch("sdk_test.runner.LabAgentClient") as client,
        ):
            plans = TestRunner(self.options).plan()
            self.assertEqual(
                [p.instance.tests_key for p in plans],
                ["lab.bare.pulse", "lab.cpp.semaphore", "lab.freertos.pulse", "lab.rtx.pulse"],
            )
            self.assertEqual({(p.platform, p.backend) for p in plans}, {("lab", "qemu")})
            for plan in plans:
                package = Path(plan.project_dir).relative_to(ROOT)
                self.assertEqual(Path(plan.build_dir), ROOT / ".sdk/bazel-bin" / package)
            build.assert_not_called()
            client.assert_not_called()

    def test_cached_projects_and_tests_are_not_discovered(self):
        app = self.root / "application"
        with patch("builtins.print"):
            create_project(app, "minimal")
        (self.root / "testcase.yaml").write_text("tests: {boot: {build_only: true}}\n")
        cache = self.root / ".sdk/bazel"
        cache.mkdir(parents=True)
        for filename in ("BUILD.bazel", "product.yaml", "testcase.yaml"):
            (cache / filename).touch()
        (plan,) = TestRunner(self.options).plan()
        self.assertEqual(Path(plan.project_dir), app)

    def test_cached_python_files_do_not_make_a_valid_pytest_suite(self):
        cache = self.root / ".sdk/bazel"
        cache.mkdir(parents=True)
        (cache / "test_cached.py").touch()
        (self.root / "testcase.yaml").write_text(
            f"tests:\n  stale:\n    project_dir: {ROOT}/examples/sf32lb57_lcd_coremark\n"
            "    harness: pytest\n"
        )
        with self.assertRaises(HarnessError):
            TestRunner(self.options).plan()

    def test_part_target_build_only_uses_soc_capabilities(self):
        folder = self.root / "standalone"
        with patch("builtins.print"):
            create_project(folder, part="SF32LB52JUD6")
        (folder / "testcase.yaml").write_text(
            "tests: {boot: {build_only: true, depends_on: [hcpu, baremetal]}}\n"
        )
        (plan,) = TestRunner(self.options).plan()
        self.assertEqual(plan.platform, "sf32lb52jud6")

    def test_sf32lb57_lcd_fixture_capabilities_do_not_require_fixed_claims(self):
        features = load_platform_features("sf32lb57-lcd")
        self.assertTrue({"hcpu", "baremetal", "i2c1", "usart1", "mpi2_nor"} <= set(features))
        self.assertEqual(jlink_device("sf32lb57-lcd"), "SF32LB57x")

    def test_independent_module_uses_root_firmware_target(self):
        folder = self.root / "standalone"
        with patch("builtins.print"):
            create_project(folder)
        (folder / "testcase.yaml").write_text("tests: {boot: {build_only: true}}\n")
        (plan,) = TestRunner(self.options).plan()
        self.assertEqual(Path(plan.build_dir), folder.resolve() / ".sdk/bazel-bin")
        with (
            patch("sdk_test.products.bazel", return_value="built") as build,
            patch("sdk_test.products.output_dir", return_value=folder / "actual-bin"),
        ):
            output, path = products.build(plan.project_dir, 3, toolchain="atfe")
        build.assert_called_once_with(
            "build", "//:firmware", "--jobs=3", cwd=folder.resolve(), toolchain="atfe", log=True
        )
        self.assertEqual((output, Path(path)), ("built", folder / "actual-bin"))

    def test_unknown_field_and_platform_mismatch_fail_before_build(self):
        self.case("    harness_confgi: {}\n")
        with self.assertRaises(DiscoveryError):
            TestRunner(self.options).plan()
        self.case()
        self.options.platform = "sf32lb57-lcd"
        with self.assertRaisesRegex(DiscoveryError, "targets lab"):
            TestRunner(self.options).plan()
        self.options.platform = "lab"
        self.options.backend = "board"
        with self.assertRaisesRegex(BackendError, "requires the qemu backend"):
            TestRunner(self.options).plan()

    def test_bad_harness_is_rejected_before_a_board_or_build(self):
        with (
            patch("sdk_test.runner.LabAgentClient") as client,
            patch("sdk_test.products.bazel") as build,
        ):
            for harness, config in (
                ("console", "record: ['[']"),
                ("pytest", "pytest_root: missing"),
            ):
                with self.subTest(harness=harness):
                    (self.root / "testcase.yaml").write_text(
                        f"tests:\n  bad:\n    project_dir: {ROOT}/examples/sf32lb57_lcd_coremark\n"
                        f"    harness: {harness}\n    harness_config: {{{config}}}\n"
                    )
                    with self.assertRaises(HarnessError):
                        TestRunner(self.options).plan()
            build.assert_not_called()
            client.assert_not_called()

    def test_console_order_and_reports(self):
        self.case("    depends_on: [text_log]\n")
        self.options.build = False
        with patch("sdk_test.backends.qemu.simulate") as guest:
            for index, trace in enumerate((["first", "second"], ["second", "first"])):
                with self.subTest(trace=trace):
                    guest.return_value = {"app": trace}
                    self.options.out_dir = str(self.root / str(index))
                    summary = TestRunner(self.options).run()
                    self.assertEqual(summary.ok, index == 0)
                    (report,) = Path(self.options.out_dir).glob("*/sifli.json")
                    self.assertEqual(json.loads(report.read_text())["summary"]["failed"], index)
                    xml = ElementTree.parse(report.with_suffix(".xml"))
                    self.assertEqual(len(xml.findall(".//failure")), index)
                    (log,) = report.parent.rglob("device.log")
                    self.assertEqual(log.read_text().splitlines(), trace)
