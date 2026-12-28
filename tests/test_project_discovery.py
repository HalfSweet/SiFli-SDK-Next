"""Exercise project selection through the exported sdk.py command interface."""

import json
import os
import shutil
import subprocess
import tempfile
import unittest
from contextlib import chdir, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import call, patch

import sdk
from tools.artifacts import publish_artifacts
from tools.config import ConfigError, Resolver, read_yaml
from tools.project import Product, built_product, create_project

ROOT = sdk.ROOT


class ProjectCommandTests(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.bin = self.folder / ".sdk/bazel-bin"
        self.output_dir = self.enterContext(
            patch("sdk_py_actions.firmware.output_dir", return_value=self.bin)
        )
        self.publish = self.enterContext(patch("sdk_py_actions.firmware.publish_artifacts"))
        self.enterContext(patch("tools.compile_commands.update"))
        self.enterContext(patch.dict(os.environ))
        for key in ("SIFLI_SDK_EXTRA_ACTIONS_PATH", "_SDK.PY_COMPLETE", "SDK_PY_DEBUG_EXCEPTIONS"):
            os.environ.pop(key, None)

    def invoke(self, directory, *args, expected=0):
        out, err = StringIO(), StringIO()
        with chdir(directory), redirect_stdout(out), redirect_stderr(err):
            status = sdk.main(list(map(str, args)))
            self.assertEqual(Path.cwd(), directory)
        self.assertEqual(status, expected, err.getvalue())
        return err.getvalue() if expected else out.getvalue()


class ProjectDiscoveryTests(ProjectCommandTests):
    def test_example_name_and_relative_path_override_discovery(self):
        project = ROOT / "examples/freertos"
        self.enterContext(patch.object(Product, "target_file", self.folder / ".sdk-target"))
        with patch("sdk_py_actions.firmware.bazel") as build:
            for directory in (project, project / "configs"):
                self.invoke(directory, "build")
                self.assertEqual(build.call_args.args[1], "//examples/freertos:firmware")
                self.assertEqual(build.call_args.kwargs["cwd"], ROOT)
                self.publish.assert_called_with(self.bin / "examples/freertos", project / "build")
            self.invoke(project / "configs", "build", ".")
            self.assertEqual(build.call_args.args[1], "//examples/freertos:firmware")
            self.publish.reset_mock()
            self.invoke(project / "configs", "build", "../../bare", "freertos")
            self.assertEqual(
                build.call_args.args[1:3],
                ("//examples/bare:firmware", "//examples/freertos:firmware"),
            )
            self.publish.assert_has_calls(
                [
                    call(self.bin / "examples/bare", ROOT / "examples/bare/build"),
                    call(self.bin / "examples/freertos", project / "build"),
                ],
                any_order=True,
            )
            build.reset_mock()
            self.invoke(project, "build", "missing-project", expected=2)
            build.assert_not_called()

    def test_standalone_project_from_subdirectory_and_project_dir(self):
        self.invoke(self.folder, "init", "app")
        project = self.folder / "app"
        nested = project / "configs"
        self.invoke(nested, "menu", "--preset", "debug", "--set", "app.runtime=rtx5", "--save")
        plan = self.invoke(self.folder, "-C", "app/configs", "plan", "--preset", "debug", "--json")
        self.assertEqual(json.loads(plan)["images"]["app"]["runtime"], "rtx5")
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke(nested, "build")
            self.assertEqual(build.call_args.args[1], "//:firmware")
            self.assertEqual(build.call_args.kwargs["cwd"], project)
            self.publish.assert_called_once_with(self.bin, project / "build")
            self.invoke(ROOT, "-C", nested, "build", "..")
            self.assertEqual(build.call_args.kwargs["cwd"], project)
            self.publish.assert_called_with(self.bin, project / "build")

    def test_run_and_flash_use_discovered_product(self):
        with (
            patch.object(Product, "target_file", self.folder / ".sdk-target"),
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("sdk_py_actions.flash_ext.simulate") as simulate,
            patch("sdk_py_actions.flash_ext.flash") as flash,
        ):
            self.invoke(ROOT / "examples/freertos/configs", "run")
            self.assertEqual(build.call_args.args[1], "//examples/freertos:firmware")
            self.assertEqual(simulate.call_args.args[0], Product.locate("freertos").source)
            self.assertEqual(simulate.call_args.args[1], ROOT / "examples/freertos/build")
            self.invoke(ROOT, "-C", "examples/sf32lb57_lcd_flash", "flash", "--dry-run")
            self.assertEqual(build.call_args.args[1], "//examples/sf32lb57_lcd_flash:firmware")
            self.assertEqual(flash.call_args.args[0], Product.locate("sf32lb57_lcd_flash"))
            self.assertEqual(flash.call_args.args[1], ROOT / "examples/sf32lb57_lcd_flash/build")

    def test_ptab_file_bypasses_discovery_and_output_stays_relative(self):
        self.invoke(self.folder, "init", "app", "--example", "sf32lb57_lcd_flash")
        nested = self.folder / "app/subdir"
        nested.mkdir()
        self.invoke(nested, "ptab", "export", "-o", "table.yaml")
        self.assertTrue((nested / "table.yaml").is_file())
        plan = json.loads(self.invoke(nested, "ptab", "usage", "--json"))
        (nested.parent / ".sdk-target").write_text("unknown_board\n")
        self.invoke(nested, "ptab", "usage", expected=1)
        table = json.loads(self.invoke(nested, "ptab", "usage", "--json", "--file", "table.yaml"))
        self.assertEqual(plan["partitions"], table["partitions"])
        self.invoke(nested, "ptab", "usage", "..", "--file", "table.yaml", expected=2)

    def test_missing_project_and_bazel_module_boundary(self):
        self.invoke(self.folder, "init", "outer")
        nested = self.folder / "outer/other"
        nested.mkdir()
        (nested / "MODULE.bazel").touch()
        with patch("sdk_py_actions.firmware.bazel") as build:
            for directory in (ROOT, self.folder, nested):
                error = self.invoke(directory, "build", expected=2)
                self.assertIn("product.yaml", error)
                self.assertIn("freertos", error)
            self.invoke(nested, "plan", expected=2)
            self.invoke(nested, "ptab", "usage", expected=2)
            build.assert_not_called()

    def test_extension_marker_does_not_hide_product(self):
        self.invoke(self.folder, "init", "app")
        ext = self.folder / "app/tools"
        ext.mkdir()
        (ext / ".project.toml").touch()
        (ext / "sdk_ext.py").write_text(
            "EXTENSION_API_VERSION = 2\n"
            "def register(registry):\n"
            "    registry.command('where', lambda ctx: print(ctx.project_dir))\n"
        )
        source = ext / "src"
        source.mkdir()
        self.assertEqual(self.invoke(self.folder, "-C", source, "where").strip(), str(ext))
        self.assertEqual(json.loads(self.invoke(source, "plan", "--json"))["board"], "lab")
        with patch("sdk_py_actions.firmware.bazel"):
            self.invoke(source, "build")
            self.publish.assert_called_once_with(self.bin, self.folder / "app/build")

    def test_init_excludes_local_target_and_build_outputs(self):
        template = self.folder / "examples/demo"
        template.mkdir(parents=True)
        for name in ("main.c", "BUILD.bazel", "product.yaml", ".sdk-target"):
            (template / name).touch()
        (template / "build").mkdir()
        (template / "build/firmware.bin").write_bytes(b"stale image")
        custom = template / "out"
        (custom / "generated").mkdir(parents=True)
        (custom / "firmware.plan.json").write_text(
            json.dumps({"format": 1, "images": {"app": {}}, "ptab": {}})
        )
        for name in ("app.bin", "firmware_app.elf", "flash.json", "generated/ptab.yaml", "keep.c"):
            (custom / name).touch()
        for name in (".bazelversion", ".bazelrc", ".bazelignore"):
            (self.folder / name).touch()
        (self.folder / ".python-version").write_bytes((ROOT / ".python-version").read_bytes())
        with patch("tools.project.ROOT", self.folder), redirect_stdout(StringIO()):
            create_project(self.folder / "app", "demo")
        app = self.folder / "app"
        self.assertFalse((app / ".sdk-target").exists())
        self.assertFalse((app / "build").exists())
        copied = [path for path in (app / "out").rglob("*") if path.is_file()]
        self.assertEqual(copied, [app / "out/keep.c"])
        ignored = (app / ".gitignore").read_text().splitlines()
        self.assertIn("/.sdk-target", ignored)
        self.assertIn("/build/", ignored)


class TargetSelectionTests(ProjectCommandTests):
    def setUp(self):
        super().setUp()
        self.invoke(self.folder, "init", "app", "--example", "minimal")
        self.project = self.folder / "app"
        self.source = self.project / "product.yaml"
        self.local = self.project / ".sdk-target"
        self.nested = self.project / "src"
        self.nested.mkdir()

    def plan(self, *args):
        return json.loads(self.invoke(self.nested, "plan", "--json", *args))

    def test_local_target_override_and_reset(self):
        original = self.source.read_bytes()
        self.invoke(self.folder, "-C", "app/src", "set-target", "NaNo")
        self.assertEqual(self.local.read_text(), "nano\n")
        self.assertEqual(self.plan()["board"], "nano")
        self.assertEqual(self.plan("--target", "sf32lb57-lcd")["board"], "sf32lb57-lcd")
        self.assertEqual(self.plan()["board"], "nano")
        self.assertIsNone(Resolver().resolve(self.source).plan["board"])
        self.invoke(self.folder, "set-target", "SF32LB52JUD6", "app")
        plan = self.plan()
        self.assertEqual((plan["board"], plan["part"]), (None, "sf32lb52jud6"))
        self.invoke(self.folder, "set-target", "--reset", "app")
        self.assertFalse(self.local.exists())
        self.assertEqual(self.plan()["part"], "sf32lb57gyd7n6")
        self.invoke(self.nested, "set-target", "--reset")
        self.assertEqual(self.source.read_bytes(), original)

    def test_bad_selection_preserves_previous_target_and_reset_repairs_state(self):
        self.invoke(self.project, "set-target", "nano")
        for target, reason in (
            ("lab", "unknown core"),
            ("missing", "Unknown target"),
            ("SF32LB52xx", "unsupported part"),
        ):
            with self.subTest(target=target):
                message = self.invoke(self.project, "set-target", target, expected=1)
                self.assertIn(reason, message)
                self.assertEqual(self.local.read_text(), "nano\n")
        self.invoke(self.project, "set-target", expected=2)
        self.invoke(self.project, "set-target", "--reset", "nano", ".", expected=2)
        self.local.write_text("nano\nsf32lb57-lcd\n")
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke(self.nested, "build", expected=1)
            build.assert_not_called()
            self.invoke(self.nested, "build", "--target", "sf32lb57-lcd")
            self.assertIn("--repo_env=SIFLI_TARGET=sf32lb57-lcd", build.call_args.args)
        self.invoke(self.project, "set-target", "--reset")
        self.assertFalse(self.local.exists())

    def test_project_board_supplies_target_partitions_and_constraint(self):
        folder = self.project / "components/boards/acme"
        folder.mkdir(parents=True)
        for name in ("board.yaml", "ptab.yaml"):
            shutil.copyfile(ROOT / "components/boards/sf32lb57-lcd" / name, folder / name)
        self.invoke(self.nested, "set-target", "ACME")
        plan = self.plan()
        self.assertEqual((plan["board"], plan["mode"]), ("acme", "xip"))
        self.assertEqual(
            plan["board_constraint"],
            {"target": "//components/boards/acme:acme", "local": True},
        )
        self.assertEqual(plan["ptab"]["source"], "components/boards/acme/ptab.yaml")
        # Selecting an SDK board watches the project path that would shadow it.
        shadow = folder.with_name("nano") / "board.yaml"
        self.assertIn(shadow, Resolver().resolve(self.source, target="nano").inputs)
        shadow.parent.mkdir()
        shutil.copyfile(folder / "board.yaml", shadow)
        message = self.invoke(self.nested, "plan", "--target", "nano", expected=1)
        self.assertIn("conflicts with SDK board", message)

    def test_preset_and_menu_edits_are_independent_of_target(self):
        configs = self.project / "configs"
        configs.mkdir()
        (configs / "demo.yaml").write_text("format: 1\nimages:\n  app: {runtime: baremetal}\n")
        original = self.source.read_bytes()
        self.invoke(self.nested, "set-target", "nano")
        args = ["--preset", "demo"]
        self.invoke(self.nested, "menu", *args, "--set", "app.runtime=freertos", "--save")
        self.assertEqual(self.plan(*args)["images"]["app"]["runtime"], "freertos")
        self.assertEqual(self.source.read_bytes(), original)
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke(self.nested, "build", *args, "--target", "SF32LB57-LCD")
            self.assertIn("--repo_env=SIFLI_TARGET=sf32lb57-lcd", build.call_args.args)
            self.assertIn("--repo_env=SIFLI_PRESET=demo", build.call_args.args)
            self.invoke(self.nested, "build", *args)
            self.assertIn("--platform_suffix=target-nano-preset-demo", build.call_args.args)
        self.invoke(self.nested, "menu", "--set", "app.runtime=rtx5", "--save")
        declared = read_yaml(self.source)
        self.assertEqual(declared["part"], "sf32lb57gyd7n6")
        self.assertNotIn("board", declared)
        self.assertEqual(self.plan()["board"], "nano")

    def test_explicit_product_ignores_other_projects_and_local_symlinks(self):
        self.invoke(self.folder, "init", "other", "--example", "minimal")
        other = self.folder / "other"
        self.invoke(other, "set-target", "nano")
        self.local.symlink_to(other / ".sdk-target")
        error = self.invoke(self.nested, "plan", expected=1)
        self.assertIn("set-target --reset", error)
        self.assertEqual(self.plan("--target", "sf32lb57-lcd")["board"], "sf32lb57-lcd")
        self.assertEqual(self.plan(str(other))["board"], "nano")
        self.invoke(self.project, "set-target", "sf32lb57-lcd")
        self.assertFalse(self.local.is_symlink())
        self.assertEqual(self.plan()["board"], "sf32lb57-lcd")
        self.assertEqual(self.plan(str(other))["board"], "nano")

    def test_target_switch_and_build_directory_override(self):
        self.invoke(self.nested, "set-target", "nano")
        for board in ("nano", "sf32lb57-lcd"):
            folder = self.bin / board
            folder.mkdir(parents=True)
            plan = self.plan("--target", board, "--mode", "sram")
            (folder / "firmware.plan.json").write_text(json.dumps(plan))
            for name in ("firmware.bin", "firmware.manifest.json", "firmware_app.elf", "app.bin"):
                (folder / name).write_text(board)

        def output(workspace, *, preset, target, mode, build_type):
            self.assertEqual(workspace, self.project)
            if target == "sf32lb57-lcd":
                self.assertEqual(mode, "sram")
            return self.bin / target

        self.output_dir.side_effect = output
        self.publish.side_effect = publish_artifacts
        default = self.project / "build/app.bin"
        custom = self.nested / "release images/app.bin"
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke(self.nested, "build")
            self.assertEqual(default.read_text(), "nano")
            self.invoke(
                self.folder,
                "-B",
                "release images",
                "-C",
                self.nested,
                "build",
                "--target",
                "sf32lb57-lcd",
                "--mode",
                "sram",
            )
            self.assertEqual(custom.read_text(), "sf32lb57-lcd")
            self.assertEqual(default.read_text(), "nano")
            self.invoke(self.nested, "build", "--target", "sf32lb57-lcd", "--mode", "sram")
            self.assertIn("--repo_env=SIFLI_MODE=sram", build.call_args.args)
            self.assertIn("--platform_suffix=target-sf32lb57-lcd-mode-sram", build.call_args.args)
            self.assertEqual(default.read_text(), "sf32lb57-lcd")
            self.invoke(self.nested, "build")
            self.assertEqual(default.read_text(), "nano")
            self.assertEqual(custom.read_text(), "sf32lb57-lcd")
            self.publish.reset_mock()
            build.side_effect = subprocess.CalledProcessError(7, "bazel")
            self.invoke(self.nested, "build", "--target", "sf32lb57-lcd", expected=7)
            self.publish.assert_not_called()
            self.assertEqual(default.read_text(), "nano")

    def test_invalid_or_ambiguous_build_directory_fails_before_compiling(self):
        self.invoke(self.folder, "init", "other/app", "--example", "minimal")
        shared = self.folder / "shared"
        shared.mkdir()
        (self.folder / "link").symlink_to(shared, target_is_directory=True)
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke(self.project, "-B", ".", "build", expected=2)
            for path in ("app", "app/product.yaml", "app/bazel-bin", "app/bazel-out/bin", "link"):
                with self.subTest(path=path):
                    self.invoke(self.folder, "-B", path, "build", "app", expected=2)
            self.invoke(self.folder, "-B", "output", "build", "app", "other/app", expected=2)
            build.assert_not_called()
            self.publish.assert_not_called()

    def test_multi_product_build_groups_by_saved_target(self):
        with (
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("tools.project.ROOT", self.folder),
        ):
            for name, target in (("one", "nano"), ("two", "sf32lb57-lcd"), ("three", "nano")):
                folder = self.folder / "examples" / name
                folder.mkdir(parents=True)
                for file in ("product.yaml", "BUILD.bazel", "main.c"):
                    (folder / file).touch()
                (folder / ".sdk-target").write_text(target + "\n")
            self.invoke(self.project, "build", "one", "two", "three")
            self.assertEqual(build.call_count, 2)
            first, second = build.call_args_list
            self.assertIn("--repo_env=SIFLI_TARGET_EXAMPLES_ONE=nano", first.args)
            self.assertIn("--repo_env=SIFLI_TARGET_EXAMPLES_THREE=nano", first.args)
            self.assertIn("--repo_env=SIFLI_TARGET_EXAMPLES_TWO=sf32lb57-lcd", second.args)
            self.publish.assert_has_calls(
                [
                    call(self.bin / "examples" / name, self.folder / "examples" / name / "build")
                    for name in ("one", "two", "three")
                ],
                any_order=True,
            )
            self.publish.reset_mock()
            build.reset_mock()
            out = self.folder / "artifacts"
            self.invoke(self.project, "--build-dir", out, "build", "one", "two", "--target", "nano")
            build.assert_called_once()
            self.assertIn("--repo_env=SIFLI_TARGET_EXAMPLES_TWO=nano", build.call_args.args)
            self.publish.assert_has_calls(
                [call(self.bin / "examples" / name, out / name) for name in ("one", "two")],
                any_order=True,
            )

    def test_run_and_flash_keep_one_target_through_artifact_verification(self):
        self.invoke(self.nested, "set-target", "sf32lb57-lcd")
        with (
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("sdk_py_actions.flash_ext.run_ram") as ram,
            patch("sdk_py_actions.flash_ext.flash") as flash,
        ):
            for check, mode, args in (
                (ram, "sram", ["run", "--mode", "sram", "--port", "mock"]),
                (flash, None, ["flash", "--dry-run"]),
            ):
                self.invoke(self.nested, *args)
                self.assertIn("--repo_env=SIFLI_TARGET=sf32lb57-lcd", build.call_args.args)
                self.output_dir.assert_called_with(
                    self.project,
                    preset=None,
                    target="sf32lb57-lcd",
                    mode=mode,
                    build_type="release",
                )
                self.assertEqual(check.call_args.kwargs["mode"], mode)
                self.assertEqual(check.call_args.kwargs["target"], "sf32lb57-lcd")
                self.assertEqual(check.call_args.args[1], self.project / "build")
                check.reset_mock()
                self.publish.side_effect = ConfigError("output unavailable")
                self.invoke(self.nested, *args, expected=1)
                check.assert_not_called()
                self.publish.side_effect = None
        plan = self.plan("--mode", "sram")
        for suffix in ("manifest.json", "plan.json", "bin"):
            (self.folder / f"firmware.{suffix}").write_bytes(b"{}")
        with patch("tools.project.unpack", return_value=(plan, {})):
            built_product(self.source, self.folder, target="sf32lb57-lcd", mode="sram")
            with self.assertRaisesRegex(ConfigError, "plans differ"):
                built_product(self.source, self.folder, target="nano")
            with self.assertRaisesRegex(ConfigError, "plans differ"):
                built_product(self.source, self.folder, target="sf32lb57-lcd", mode="xip")

    def test_mode_is_temporary_and_follows_the_effective_target(self):
        self.invoke(self.project, "set-target", "sf32lb57-lcd")
        original = self.source.read_bytes()
        default = self.plan()
        self.assertEqual(default["mode"], "xip")
        self.assertEqual(set(default["images"]), {"app", "bootloader"})
        self.assertIn("ptab", default)
        self.assertEqual(self.plan("--mode", "xip"), default)
        sram = self.plan("--mode", "sram")
        self.assertEqual(sram["mode"], "sram")
        self.assertEqual(set(sram["images"]), {"app"})
        self.assertNotIn("ptab", sram)
        self.assertEqual(self.plan("--target", "SF32LB57GYD7N6")["mode"], "sram")
        self.assertEqual(self.plan(), default)
        self.assertEqual(self.source.read_bytes(), original)
        self.assertEqual(self.local.read_text(), "sf32lb57-lcd\n")
        self.invoke(self.project, "plan", "--target", "SF32LB57GYD7N6", "--mode", "xip", expected=1)
        self.invoke(self.project, "build", "--mode", "nor", expected=2)

    def test_menu_does_not_persist_boot_inputs_or_generated_images(self):
        self.invoke(self.project, "set-target", "sf32lb57-lcd")
        before = read_yaml(self.source)
        for mode, runtime in (("sram", "freertos"), ("xip", "baremetal")):
            self.invoke(
                self.project, "menu", "--mode", mode, "--set", f"app.runtime={runtime}", "--save"
            )
            before["images"]["app"]["runtime"] = runtime
            self.assertEqual(read_yaml(self.source), before)
            self.assertEqual(self.plan()["mode"], "xip")
        self.invoke(
            self.project,
            "menu",
            "--mode",
            "xip",
            "--set",
            "bootloader.runtime=baremetal",
            "--save",
            expected=1,
        )
        self.assertEqual(read_yaml(self.source), before)


class BootModeTests(ProjectCommandTests):
    def setUp(self):
        super().setUp()
        self.invoke(self.folder, "init", "display", "--example", "sf32lb57_lcd_lvgl")
        self.project = self.folder / "display"
        self.source = self.project / "product.yaml"

    def plan(self, *options):
        return json.loads(self.invoke(self.project, "plan", "--json", *options))

    def test_switching_modes_in_place_replaces_only_the_firmware_set(self):
        for mode in ("xip", "sram"):
            folder = self.bin / mode
            folder.mkdir(parents=True)
            plan = self.plan("--mode", mode)
            (folder / "firmware.plan.json").write_text(json.dumps(plan))
            files = ["app.bin", "firmware_app.elf"]
            if mode == "xip":
                files += [
                    "ftab.bin",
                    "flash.json",
                    "generated/ptab.yaml",
                    "bootloader.bin",
                    "firmware_bootloader.elf",
                ]
            else:
                files += ["firmware.bin", "firmware.manifest.json"]
            for name in files:
                (folder / name).parent.mkdir(exist_ok=True)
                (folder / name).write_text(mode)
        self.output_dir.side_effect = lambda workspace, *, preset, target, mode, build_type: (
            self.bin / (mode or "xip")
        )
        self.publish.side_effect = publish_artifacts
        with patch("sdk_py_actions.firmware.bazel") as build:
            for override in (None, "sram", "xip", None):
                self.invoke(self.project, "build", *(["--mode", override] if override else []))
                if override:
                    self.assertIn(f"--repo_env=SIFLI_MODE={override}", build.call_args.args)
                else:
                    self.assertFalse(any("SIFLI_MODE" in arg for arg in build.call_args.args))
                output = self.project / "build"
                self.assertEqual((output / "app.bin").read_text(), override or "xip")
                for path in ("ftab.bin", "bootloader.bin", "flash.json", "generated/ptab.yaml"):
                    self.assertEqual((output / path).exists(), override != "sram")
                self.assertEqual((output / "firmware.bin").exists(), override == "sram")

    def test_incompatible_actions_stop_before_build_or_any_device_access(self):
        with (
            patch.object(Product, "target_file", self.folder / ".sdk-target"),
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("sdk_py_actions.flash_ext.run_xip") as xip,
            patch("sdk_py_actions.flash_ext.run_installed") as ble,
            patch("sdk_py_actions.flash_ext.run_ram") as ram,
            patch("sdk_py_actions.flash_ext.flash") as flash,
        ):
            for options in ([], ["--mode", "xip"]):
                message = self.invoke(self.project, "run", "--port", "mock", *options, expected=1)
                self.assertIn("--mode sram", message)
            self.invoke(self.project, "flash", "--port", "mock", "--mode", "sram", expected=2)
            self.invoke(self.project, "flash", "bare", "--dry-run", expected=1)
            for action in (build, xip, ble, ram, flash):
                action.assert_not_called()

    def test_only_specialized_xip_runners_check_installed_firmware(self):
        with (
            patch.object(Product, "target_file", self.folder / ".sdk-target"),
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("sdk_py_actions.flash_ext.run_xip") as xip,
            patch("sdk_py_actions.flash_ext.run_installed") as ble,
            patch("sdk_py_actions.flash_ext.run_ram") as ram,
        ):
            self.invoke(self.project, "run", "sf32lb57_lcd_coremark", "--mode", "xip", "--port", "mock")
            xip.assert_called_once()
            self.assertTrue(xip.call_args.args[0]["xip"])
            self.invoke(self.project, "run", "sf32lb57_lcd_gatt", "--port", "mock")
            ble.assert_called_once()
            self.invoke(
                self.project, "run", "sf32lb57_lcd_gatt", "--port", "mock", "--mode", "sram", expected=1
            )
            ble.assert_called_once()
            build.assert_not_called()
            ram.assert_not_called()
            self.invoke(self.project, "run", "sf32lb57_lcd_coremark", "--mode", "sram", "--port", "mock")
            self.assertIn(
                "--repo_env=SIFLI_MODE_EXAMPLES_SF32LB57_LCD_COREMARK=sram", build.call_args.args
            )
            self.assertEqual(ram.call_args.kwargs["mode"], "sram")
            xip.assert_called_once()
