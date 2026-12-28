"""Run cleanup and cache commands against isolated application and SDK workspaces."""

import json
import os
import tempfile
import unittest
from contextlib import chdir, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

import sdk


class CacheCommandTests(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.root = self.folder / "sdk"
        self.first = self.root / "examples/first"
        self.second = self.root / "examples/second"
        self.app = self.folder / "app"
        for project in (self.first, self.second, self.app):
            (project / "src").mkdir(parents=True)
            (project / "product.yaml").touch()
            (project / "BUILD.bazel").touch()
        for workspace in (self.app, self.root):
            (workspace / "MODULE.bazel").touch()
        self.enterContext(patch.dict(os.environ))
        for key in ("SIFLI_SDK_EXTRA_ACTIONS_PATH", "_SDK.PY_COMPLETE", "SDK_PY_DEBUG_EXCEPTIONS"):
            os.environ.pop(key, None)
        # Import the CLI with the real example list before switching to the test workspace.
        self.enterContext(patch("sdk_py_actions.core_ext.ROOT", self.root))
        self.enterContext(patch("tools.project.ROOT", self.root))
        self.clean_cache = self.enterContext(patch("tools.bazel.clean_cache"))
        self.cache_info = self.enterContext(patch("tools.bazel.cache_info"))
        self.info = {
            "workspace": str(self.root),
            "output_base": {"path": str(self.root / ".sdk/bazel"), "bytes": 1536},
            "repository_cache": {"path": str(self.folder / "downloads"), "bytes": 2**30},
        }
        self.cache_info.return_value = self.info

    def invoke(self, cwd, *args, expected=0):
        out, err = StringIO(), StringIO()
        with chdir(cwd), redirect_stdout(out), redirect_stderr(err):
            status = sdk.main(list(map(str, args)))
        self.assertEqual(status, expected, err.getvalue())
        return err.getvalue() if expected else out.getvalue()

    def publish(self, directory):
        directory.mkdir(parents=True, exist_ok=True)
        plan = {"format": 1, "images": {"app": {}}, "bundle_size": 65536}
        (directory / "firmware.plan.json").write_text(json.dumps(plan))
        image = directory / "app.bin"
        image.touch()
        return image

    def test_clean_from_subdirectory_only_removes_published_files(self):
        image = self.publish(self.app / "build")
        other = self.publish(self.app / "build/other")
        target = self.app / ".sdk-target"
        target.write_text("invalid target")
        self.invoke(self.app / "src", "clean")
        self.assertFalse(image.exists())
        self.assertTrue(other.exists())
        self.assertEqual(target.read_text(), "invalid target")
        self.assertIn("No published firmware", self.invoke(self.app, "clean"))
        self.clean_cache.assert_not_called()

    def test_named_clean_and_explicit_directory_relative_to_dash_c(self):
        default = self.publish(self.first / "build")
        custom = self.publish(self.root / "out/first")
        self.invoke(self.folder, "-C", self.root, "-B", "out/first", "clean", "first")
        self.assertTrue(default.exists())
        self.assertFalse(custom.exists())
        self.invoke(self.second, "clean", "first")
        self.assertFalse(default.exists())
        self.clean_cache.assert_not_called()

    def test_fullclean_removes_one_publication_before_shared_cache(self):
        first = self.publish(self.first / "build")
        second = self.publish(self.second / "build")
        self.clean_cache.side_effect = lambda _: self.assertFalse(first.exists())
        text = self.invoke(self.root, "fullclean", "first")
        self.clean_cache.assert_called_once_with(self.root)
        self.assertIn("All SDK examples", text)
        self.assertTrue(second.exists())

    def test_fullclean_in_standalone_workspace_with_custom_output(self):
        default = self.publish(self.app / "build")
        custom = self.publish(self.app / "src/out")
        text = self.invoke(self.root, "-C", self.app / "src", "-B", "out", "fullclean")
        self.clean_cache.assert_called_once_with(self.app)
        self.assertNotIn("All SDK examples", text)
        self.assertTrue(default.exists())
        self.assertFalse(custom.exists())

    def test_workspace_only_commands_accept_sdk_root_and_nonproject_subdirectories(self):
        first = self.publish(self.first / "build")
        for directory in (self.root, self.root / "examples"):
            with self.subTest(directory=directory):
                self.invoke(directory, "clean", expected=2)
                self.invoke(directory, "fullclean")
                self.clean_cache.assert_called_once_with(self.root)
                self.clean_cache.reset_mock()
                self.assertTrue(first.exists())
                actual = self.invoke(directory, "cache", "info", "--json")
                self.assertEqual(json.loads(actual), self.info)
                self.cache_info.assert_called_once_with(self.root)
                self.cache_info.reset_mock()

    def test_cache_info_reports_both_scopes_and_resolves_an_explicit_project(self):
        report = self.invoke(self.app, "cache", "info", "first")
        self.cache_info.assert_called_once_with(self.root)
        for label in ("Local", "Global", "1.5 KiB", "1.0 GiB"):
            self.assertIn(label, report)
        for name in ("output_base", "repository_cache"):
            self.assertIn(self.info[name]["path"], report)
        self.invoke(self.root, "cache", "info", "../app")
        self.cache_info.assert_called_with(self.app)
        self.invoke(self.first / "src", "cache", "info")
        self.cache_info.assert_called_with(self.root)

    def test_no_implicit_workspace_outside_sdk_or_in_nested_bazel_module(self):
        nested = self.root / "nested"
        nested.mkdir()
        (nested / "MODULE.bazel").touch()
        for directory in (self.folder, nested):
            self.invoke(directory, "fullclean", expected=2)
            self.invoke(directory, "cache", "info", expected=2)
        self.invoke(self.root, "-B", "out", "fullclean", expected=2)
        self.invoke(self.first, "-B", "out", "cache", "info", expected=2)
        self.clean_cache.assert_not_called()
        self.cache_info.assert_not_called()

    def test_protected_paths_and_bad_plans_stop_before_cache_cleanup_or_build(self):
        image = self.publish(self.app / "output/custom")
        (self.app / "alias").symlink_to(self.app / "output", target_is_directory=True)
        (self.app / "bazel-bin").symlink_to(self.app / "output", target_is_directory=True)
        with patch("sdk_py_actions.firmware.bazel") as build:
            for directory in (
                ".sdk",
                ".sdk/bazel/bin",
                ".SDK/bazel/bin",
                "bazel-bin/custom",
                "bazel-out/sub",
                "bazel-testlogs",
                "bazel-app/sub",
                "alias/custom",
                "missing/../alias/custom",
                "output/custom",
            ):
                with self.subTest(directory=directory):
                    self.invoke(self.app, "-B", directory, "fullclean", expected=2)
                    self.invoke(self.app, "-B", directory, "build", expected=2)
            build.assert_not_called()
        self.assertTrue(image.exists())
        published = self.publish(self.app / "build")
        (self.app / "build/firmware.plan.json").write_text("{")
        self.invoke(self.app, "fullclean", expected=1)
        self.assertTrue(published.exists())
        self.clean_cache.assert_not_called()
