"""Keep target selection in sync across Bazel plan generation and artifact lookup."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.bazel import bazel, output_dir, product_flags
from tools.config import ROOT
from tools.project import TARGET_FILE, Product


class TargetBazelTests(unittest.TestCase):
    def test_target_is_scoped_to_each_selected_package(self):
        products = [Product(ROOT, "examples/minimal"), Product(ROOT, "examples/nano_sht30")]
        self.assertEqual(product_flags(products, None), [])
        self.assertEqual(
            product_flags(products, None, target="sf32lb52jud6"),
            [
                "--repo_env=SIFLI_TARGET_EXAMPLES_MINIMAL=sf32lb52jud6",
                "--repo_env=SIFLI_TARGET_EXAMPLES_NANO_SHT30=sf32lb52jud6",
                "--platform_suffix=target-sf32lb52jud6",
            ],
        )
        self.assertEqual(
            product_flags(products, None, mode="sram"),
            [
                "--repo_env=SIFLI_MODE_EXAMPLES_MINIMAL=sram",
                "--repo_env=SIFLI_MODE_EXAMPLES_NANO_SHT30=sram",
                "--platform_suffix=mode-sram",
            ],
        )

    def test_standalone_build_and_lookup_share_the_same_output_tree(self):
        workspace = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (workspace / "configs").mkdir()
        (workspace / "configs/release.yaml").write_text("format: 1\n", encoding="utf-8")
        product = Product(workspace, "")
        for preset, target, mode, suffix in [
            (None, None, None, []),
            ("release", None, None, ["--platform_suffix=preset-release"]),
            (None, "nano", None, ["--platform_suffix=target-nano"]),
            ("release", "nano", None, ["--platform_suffix=target-nano-preset-release"]),
            (None, None, "sram", ["--platform_suffix=mode-sram"]),
            (
                "release",
                "sf32lb57-lcd",
                "xip",
                ["--platform_suffix=target-sf32lb57-lcd-preset-release-mode-xip"],
            ),
        ]:
            with self.subTest(preset=preset, target=target, mode=mode):
                flags = product_flags([product], preset, target=target, mode=mode)
                expected = []
                if preset:
                    expected.append("--repo_env=SIFLI_PRESET=release")
                if target:
                    expected.append(f"--repo_env=SIFLI_TARGET={target}")
                if mode:
                    expected.append(f"--repo_env=SIFLI_MODE={mode}")
                self.assertEqual(flags, expected + suffix)
                with patch("tools.bazel.bazel", return_value=f"{workspace}/bin\n") as info:
                    location = output_dir(workspace, preset=preset, target=target, mode=mode)
                    self.assertEqual(location, workspace / "bin")
                    info.assert_called_once_with(
                        "info", "bazel-bin", *suffix, capture=True, cwd=workspace
                    )

    def test_build_type_selects_the_compilation_mode_for_build_and_lookup(self):
        workspace = Path(self.enterContext(tempfile.TemporaryDirectory()))
        product = Product(workspace, "")
        for build_type, flag in [
            ("debug", "--compilation_mode=dbg"),
            ("release", "--compilation_mode=opt"),
        ]:
            with self.subTest(build_type=build_type):
                self.assertEqual(product_flags([product], None, build_type=build_type), [flag])
                self.assertEqual(
                    product_flags([product], None, target="nano", build_type=build_type),
                    ["--repo_env=SIFLI_TARGET=nano", "--platform_suffix=target-nano", flag],
                )
                with patch("tools.bazel.bazel", return_value=f"{workspace}/bin\n") as info:
                    output_dir(workspace, build_type=build_type)
                    info.assert_called_once_with(
                        "info", "bazel-bin", flag, capture=True, cwd=workspace
                    )

    def test_output_base_and_links_are_scoped_to_the_module(self):
        workspace = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve() / "my app"
        workspace.mkdir()
        with (
            patch("tools.bazel.shutil.which", return_value="bazel"),
            patch("tools.bazel.subprocess.run") as run,
        ):
            for command in ("build", "test", "info", "shutdown"):
                with self.subTest(command=command):
                    bazel(command, cwd=workspace)
                    argv = run.call_args.args[0]
                    self.assertEqual(run.call_args.kwargs["cwd"], workspace)
                    self.assertEqual(
                        argv[:3], ["bazel", f"--output_base={workspace / '.sdk/bazel'}", command]
                    )
                    self.assertEqual(
                        "--symlink_prefix=.sdk/bazel-" in argv, command in ("build", "test")
                    )

    def test_shell_cannot_override_the_plan_or_affect_other_products(self):
        workspace = Path(self.enterContext(tempfile.TemporaryDirectory()))
        inherited = {
            "SIFLI_TARGET": "lab",
            "SIFLI_TARGET_EXAMPLES_MINIMAL": "lab",
            "SIFLI_TARGET_EXAMPLES_FREERTOS": "nano",
            "SIFLI_PRESET": "debug",
            "SIFLI_PRESET_EXAMPLES_FREERTOS": "release",
            "SIFLI_MODE": "xip",
            "SIFLI_MODE_EXAMPLES_MINIMAL": "sram",
        }
        explicit = "--repo_env=SIFLI_TARGET_EXAMPLES_MINIMAL=nano"
        with (
            patch.dict(os.environ, inherited, SIFLI_TARGETING="keep"),
            patch("tools.bazel.shutil.which", return_value="bazel"),
            patch("tools.bazel.subprocess.run") as run,
        ):
            bazel("build", explicit, "//examples/minimal:firmware", cwd=workspace)
        self.assertIn(explicit, run.call_args.args[0])
        env = run.call_args.kwargs["env"]
        self.assertTrue(inherited.keys().isdisjoint(env))
        self.assertEqual(env["SIFLI_TARGETING"], "keep")

    def test_repository_protocol_combines_target_and_preset_inputs(self):
        workspace = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        source = workspace / "product.yaml"
        shutil.copyfile(ROOT / "examples/minimal/product.yaml", source)
        # Only the CLI consults local state. A plain Bazel build uses the declared part.
        local = workspace / TARGET_FILE
        local.write_text("lab\n", encoding="utf-8")
        preset = workspace / "configs/release.yaml"
        preset.parent.mkdir()
        preset.write_text("format: 1\nimages:\n  app: {runtime: freertos}\n", encoding="utf-8")
        command = [sys.executable, "-m", "tools.emit", str(source), "{}"]
        result = json.loads(subprocess.check_output([*command, "release", "nano"], cwd=ROOT))
        plan = result["plan"]
        self.assertEqual((plan["board"], plan["part"]), ("nano", "sf32lb52jud6"))
        self.assertEqual(plan["preset"], "release")
        self.assertEqual(plan["images"]["app"]["runtime"], "freertos")
        self.assertIn(str(ROOT / "components/boards/nano/board.yaml"), result["inputs"])
        self.assertIn(str(preset), result["inputs"])

        default = json.loads(subprocess.check_output([*command, "", ""], cwd=ROOT))
        self.assertIsNone(default["plan"]["board"])
        self.assertEqual(default["plan"]["part"], "sf32lb57gyd7n6")
        self.assertNotIn(str(preset), default["inputs"])
        self.assertNotIn(str(local), default["inputs"])

    def test_repository_protocol_selects_mode_for_one_invocation(self):
        source = ROOT / "examples/sf32lb57_lcd_lvgl/product.yaml"
        command = [sys.executable, "-m", "tools.emit", str(source), "{}", "", ""]
        for mode, expected in (("", "xip"), ("sram", "sram"), ("xip", "xip")):
            with self.subTest(mode=mode):
                response = json.loads(subprocess.check_output([*command, mode], cwd=ROOT))
                plan = response["plan"]
                self.assertEqual(plan["mode"], expected)
                self.assertEqual("ptab" in plan, expected == "xip")
                self.assertEqual("bootloader" in plan["images"], expected == "xip")
                self.assertEqual(plan["images"]["app"]["xip"], expected == "xip")
                self.assertEqual(
                    str(ROOT / "components/boards/sf32lb57-lcd/ptab.yaml") in response["inputs"],
                    expected == "xip",
                )
