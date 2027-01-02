"""Exercise the public SDK v2 extension API from independent product directories."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import chdir, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from textwrap import dedent
from unittest.mock import patch

import sdk  # Set up the same module search path as the SDK executable.

# isort: split
from sdk_py_actions.cli import loader
from sdk_py_actions.errors import EnvironmentError as SdkEnvironmentError

ROOT = sdk.ROOT


class ExtensionTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name).resolve()
        self.project = self.folder / "project"
        self.project.mkdir()
        self.output_dir = self.enterContext(
            patch("sdk_py_actions.firmware.output_dir", return_value=self.folder / ".sdk/bazel-bin")
        )
        self.publish = self.enterContext(patch("sdk_py_actions.firmware.publish_artifacts"))
        self.enterContext(patch("tools.compile_commands.update"))
        # Tests of extensions use the declared defaults of the repository examples.
        self.enterContext(patch("tools.project.Product.target_file", self.folder / ".sdk-target"))
        self.addCleanup(setattr, sys, "path", sys.path.copy())
        self.enterContext(patch.dict(os.environ))
        for key in ("SIFLI_SDK_EXTRA_ACTIONS_PATH", "_SDK.PY_COMPLETE", "SDK_PY_DEBUG_EXCEPTIONS"):
            os.environ.pop(key, None)

    def write(self, name, body):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(dedent(body), encoding="utf-8")
        return path

    def invoke(self, *args, expected=0):
        output = StringIO()
        errors = StringIO()
        with redirect_stdout(output), redirect_stderr(errors):
            code = sdk.main(["-C", str(self.project), *args])
        self.assertEqual(code, expected, errors.getvalue())
        return output.getvalue(), errors.getvalue()

    def test_init_defaults_and_example_selection(self):
        self.invoke("init", "default_app")
        self.assertEqual(
            (self.project / "default_app/product.yaml").read_bytes(),
            (ROOT / "examples/freertos/product.yaml").read_bytes(),
        )
        self.invoke("init", "sf32lb57_lcd", "--example", "sf32lb57_lcd_gatt")
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke("build", "sf32lb57_lcd")
            build.assert_called_once_with(
                "build",
                "//:firmware",
                "--compilation_mode=opt",
                cwd=self.project / "sf32lb57_lcd",
                toolchain="gcc",
            )
            self.publish.assert_called_once_with(
                self.folder / ".sdk/bazel-bin", self.project / "sf32lb57_lcd/build"
            )
        self.invoke("init", "rejected", "--example", "../sf32lb57_lcd", expected=2)
        self.assertFalse((self.project / "rejected").exists())

    def test_presets_follow_the_product_across_cli_commands(self):
        self.invoke("init", "work")
        project = self.project / "work"
        original = (project / "product.yaml").read_bytes()
        self.invoke("menu", "work", "--preset", "debug", "--set", "app.runtime=rtx5", "--save")
        self.assertEqual((project / "product.yaml").read_bytes(), original)
        output, _ = self.invoke("plan", "work", "--preset", "debug", "--json")
        self.assertEqual(json.loads(output)["images"]["app"]["runtime"], "rtx5")
        output, _ = self.invoke("plan", "work", "--json")
        self.assertEqual(json.loads(output)["images"]["app"]["runtime"], "freertos")
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke("build", "work", "freertos", "--preset", "release")
            self.assertEqual(build.call_count, 2)
            self.assertIn("--repo_env=SIFLI_PRESET=release", build.call_args_list[0].args)
            self.assertIn("--repo_env=SIFLI_PRESET_EXAMPLES_FREERTOS=release", build.call_args.args)
            self.assertIn("--platform_suffix=preset-release", build.call_args.args)
            build.reset_mock()
            _, error = self.invoke("build", "work", "--preset", "missing", expected=1)
            self.assertIn("unknown preset", error)
            build.assert_not_called()

    def test_shell_variables_cannot_silently_select_another_preset(self):
        os.environ["SIFLI_PRESET"] = "debug"
        os.environ["SIFLI_PRESET_EXAMPLES_FREERTOS"] = "debug"
        with (
            patch("tools.bazel.shutil.which", return_value="bazel"),
            patch("tools.bazel.subprocess.run") as run,
        ):
            self.invoke("build", "freertos", "--preset", "release")
            self.assertIn(
                "--repo_env=SIFLI_PRESET_EXAMPLES_FREERTOS=release", run.call_args.args[0]
            )
            self.assertNotIn("SIFLI_PRESET", run.call_args.kwargs["env"])
            self.assertNotIn("SIFLI_PRESET_EXAMPLES_FREERTOS", run.call_args.kwargs["env"])

    def test_run_and_flash_verify_the_selected_build(self):
        self.invoke("init", "lcd", "--example", "sf32lb57_lcd_lvgl")
        self.write(
            "project/lcd/configs/debug.yaml", "format: 1\nimages:\n  app: {runtime: baremetal}\n"
        )
        with (
            patch("sdk_py_actions.firmware.bazel") as build,
            patch("sdk_py_actions.flash_ext.run_ram") as ram,
            patch("sdk_py_actions.flash_ext.flash") as flash,
        ):
            for command, mode, check, options in [
                ("run", "sram", ram, ["--port", "mock"]),
                ("flash", "xip", flash, ["--dry-run"]),
            ]:
                options += ["--preset", "debug", "--mode", mode, "--build-type", "debug"]
                self.invoke("-B", "debug", command, "lcd", *options)
                self.assertIn("--compilation_mode=dbg", build.call_args.args)
                self.assertIn("--repo_env=SIFLI_PRESET=debug", build.call_args.args)
                self.assertIn(f"--repo_env=SIFLI_MODE={mode}", build.call_args.args)
                self.output_dir.assert_called_with(
                    self.project / "lcd",
                    preset="debug",
                    target=None,
                    mode=mode,
                    build_type="debug",
                )
                self.publish.assert_called_with(
                    self.folder / ".sdk/bazel-bin", self.project / "debug"
                )
                self.assertEqual(check.call_args.args[1], self.project / "debug")
                self.assertEqual(check.call_args.kwargs["preset"], "debug")
                self.assertEqual(check.call_args.kwargs["mode"], mode)

    def test_builtin_commands_and_product_paths(self):
        command, report, _ = sdk.init_cli(["-C", str(self.project), "--help"])
        self.assertIn("core (builtin)", report.loaded)
        self.assertIn("lab-agent", command.commands)
        self.assertIn("run", command.commands["test"].commands)
        previous = Path.cwd()
        output, _ = self.invoke("plan", "bare", "--json")
        self.assertEqual(json.loads(output)["board"], "lab")
        self.assertEqual(Path.cwd(), previous)
        with patch("sdk_py_actions.firmware.bazel") as build:
            self.invoke("build", "bare", "freertos", "-t", "atfe")
            build.assert_called_once_with(
                "build",
                "//examples/bare:firmware",
                "//examples/freertos:firmware",
                "--compilation_mode=opt",
                cwd=ROOT,
                toolchain="atfe",
            )
            self.invoke("build", "bare", "--build-type", "debug")
            self.assertIn("--compilation_mode=dbg", build.call_args.args)
            build.reset_mock()
            self.invoke("build", "bare", "--build-type", "profile", expected=2)
            build.assert_not_called()
        with patch("sdk_py_actions.firmware.bazel") as compile_image:
            self.invoke("flash", "bare", expected=2)
            self.invoke("flash", "bare", "--port", "mock", "--dry-run", expected=2)
            self.invoke("flash", "bare", "--dry-run", "--backup", "--app-only", expected=2)
            compile_image.assert_not_called()

    def test_external_and_project_commands_share_group_context(self):
        self.write(
            "extra/demo_ext.py",
            """
            from sdk_py_actions.cli.registry import CommandRegistry
            EXTENSION_ID = "demo"
            EXTENSION_VERSION = "1.0.0"
            EXTENSION_API_VERSION = 2
            MIN_SDK_VERSION = None

            def register(registry: CommandRegistry):
                assert registry.api_version == 2
                registry.group("demo", aliases=["d"], options=[{"names": ["--prefix"]}])
                registry.command("demo/hello", hello, aliases=["hi"],
                                 options=[{"names": ["--name"], "default": "world"}])

            def hello(sdk_ctx, name):
                print(sdk_ctx.config.group_options["demo"]["prefix"], name)
        """,
        )
        self.write(
            "project/sdk_ext.py",
            """
            import json
            from sdk_py_actions.cli.context import SdkContext
            EXTENSION_API_VERSION = 2

            def upper(ctx, args):
                args["word"] = args["word"].upper()

            def register(registry):
                registry.command("demo/product", show, before_invoke=upper,
                                 arguments=[{"names": ["word"]}])

            def show(ctx: SdkContext, word):
                assert isinstance(ctx, SdkContext)
                result = ctx.runner.run([ctx.env["PYTHON"], "-c", "print(42)"],
                                        cwd=ctx.project_dir, capture_output=True)
                print(json.dumps([ctx.env["BSP_ROOT"], ctx.build_dir, word, result.stdout.strip()]))
        """,
        )
        os.environ["SIFLI_SDK_EXTRA_ACTIONS_PATH"] = str(self.folder / "extra")
        out, _ = self.invoke("d", "--prefix", "Hello", "hi")
        self.assertEqual(out, "Hello world\n")
        out, _ = self.invoke("demo", "product", "hello")
        self.assertEqual(json.loads(out)[1], str(self.project / "build"))
        out, _ = self.invoke("--build-dir", "relative output", "demo", "product", "hello")
        self.assertEqual(json.loads(out)[1], str(self.project / "relative output"))
        out, _ = self.invoke("-B", str(self.folder / "out"), "demo", "product", "hello")
        self.assertEqual(
            json.loads(out), [str(self.project), str(self.folder / "out"), "HELLO", "42"]
        )

    def test_package_and_object_extensions_with_the_same_basename(self):
        self.write(
            "first/same_ext/__init__.py",
            """
            from .greeting import greet
            EXTENSION_API_VERSION = 2

            def register(registry):
                registry.command("one", greet)
        """,
        )
        self.write("first/same_ext/greeting.py", "def greet(ctx): print('first')")
        self.write(
            "second/same_ext.py",
            """
            class Plugin:
                api_version = 2
                id = "other"
                def register(self, registry):
                    registry.command("two", lambda ctx: print("second"))
            extension = Plugin()
        """,
        )
        for sep in (";", os.pathsep):
            with self.subTest(separator=sep):
                os.environ["SIFLI_SDK_EXTRA_ACTIONS_PATH"] = sep.join(
                    str(self.folder / name) for name in ("first", "second", "first")
                )
                self.assertEqual(self.invoke("one"), ("first\n", ""))
                self.assertEqual(self.invoke("two"), ("second\n", ""))

    def test_project_discovery_stops_at_bazel_module_boundary(self):
        self.write("project/product.yaml", "")
        self.write(
            "project/sdk_ext.py",
            """
            EXTENSION_API_VERSION = 2
            def register(registry):
                registry.command("project-tool", lambda ctx: print(ctx.project_dir))
            """,
        )
        source = self.project / "src"
        source.mkdir()
        with chdir(source):
            output = StringIO()
            with redirect_stdout(output):
                self.assertEqual(sdk.main(["project-tool"]), 0)
            self.assertEqual(output.getvalue().strip(), str(self.project))
            self.write("project/src/MODULE.bazel", "")
            command, _, _ = sdk.init_cli(["--help"])
            self.assertNotIn("project-tool", command.commands)

    def test_skipped_registration_leaves_no_partial_commands_or_aliases(self):
        self.write(
            "project/sdk_ext.py",
            """
            EXTENSION_API_VERSION = 2

            def register(registry):
                registry.command("partial", print)
                registry.command("collision", print, aliases=["build"])
        """,
        )
        out, err = self.invoke("--help")
        self.assertIn("skipped extension", err)
        self.assertIn("Alias conflict", err)
        self.assertNotIn("partial", out)
        self.assertNotIn("collision", out)
        _, err = self.invoke("--strict-extensions", "--help", expected=3)
        self.assertIn("Alias conflict", err)

    def test_incompatible_and_missing_plugins(self):
        self.write("project/sdk_ext.py", "EXTENSION_API_VERSION = 1")
        os.environ["SIFLI_SDK_EXTRA_ACTIONS_PATH"] = str(self.folder / "missing")
        _, err = self.invoke("--help")
        self.assertIn("directory does not exist", err)
        self.assertIn("API version mismatch", err)
        self.invoke("--strict-extensions", "--help", expected=3)
        with (
            patch.object(loader, "BUILTINS", self.folder / "missing"),
            self.assertRaises(SdkEnvironmentError),
        ):
            sdk.init_cli(["--help"])

    def test_response_files_and_exit_status_reach_the_shell(self):
        self.write(
            "project/sdk_ext.py",
            """
            EXTENSION_API_VERSION = 2
            def register(registry):
                registry.command("status", lambda ctx: 7)
        """,
        )
        self.write("args/command", "status")
        options = self.write("options", f'-C "{self.project}" @args/command')
        result = subprocess.run(
            [sys.executable, ROOT / "sdk.py", "@" + str(options)],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 7, result.stderr)
        self.write("args/command", "@../options")
        with self.assertRaisesRegex(sdk.UsageError, "Circular"):
            sdk.expand_file_arguments(["@" + str(options)])

    def test_required_option_is_enforced(self):
        self.write(
            "project/sdk_ext.py",
            """
            EXTENSION_API_VERSION = 2

            def register(registry):
                registry.command(
                    "need-out",
                    lambda ctx, output: print(output),
                    options=[{"names": ["-o", "--output"], "required": True}],
                )
            """,
        )
        _, err = self.invoke("need-out", expected=2)
        self.assertIn("--output", err)
        out, _ = self.invoke("need-out", "-o", "result.bin")
        self.assertEqual(out, "result.bin\n")

    def test_test_runner_status_is_not_discarded(self):
        with patch("sdk_test.cli.run_tests", return_value=1) as run:
            self.invoke("test", "run", "--no-build", "--param", "mode=a=b", expected=1)
            options = run.call_args.args[0]
            self.assertEqual(options.param_overrides, {"mode": "a=b"})
            self.assertFalse(options.build)
        self.invoke("test", "run", "--param", "bad", expected=2)
        self.invoke("test", "run", "--solution", expected=2)
