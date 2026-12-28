"""Check Bazel directory ownership, link migration and non-destructive inspection."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.bazel import BAZEL_BIN, BAZEL_OUTPUT_BASE, _file_bytes, bazel, cache_info, clean_cache
from tools.config import ConfigError


class BazelCacheTests(unittest.TestCase):
    def setUp(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.workspace = temp / "my application"
        self.workspace.mkdir()
        self.base = self.workspace / BAZEL_OUTPUT_BASE
        self.downloads = temp / "global downloads"
        self.downloads.mkdir()
        (self.downloads / "archive").write_bytes(b"abc")
        self.enterContext(patch("tools.bazel.shutil.which", return_value="bazel"))
        self.run_bazel = self.enterContext(patch("tools.bazel.subprocess.run"))
        self.run_bazel.return_value = subprocess.CompletedProcess(
            [], 0, stdout=f"{self.downloads}\n"
        )

    def output(self, base):
        base.mkdir(parents=True)
        (base / "DO_NOT_BUILD_HERE").write_text(str(self.workspace))
        return base / "execroot/_main"

    def test_inspection_on_a_clean_workspace_leaves_no_state(self):
        info = cache_info(self.workspace)
        self.assertEqual(info["workspace"], str(self.workspace))
        self.assertEqual(info["output_base"], {"path": str(self.base), "bytes": 0})
        self.assertEqual(info["repository_cache"], {"path": str(self.downloads), "bytes": 3})
        args = self.run_bazel.call_args.args[0]
        self.assertIn("--batch", args)
        self.assertEqual(args[-2:], ["info", "repository_cache"])
        scratch = Path(args[2].removeprefix("--output_base="))
        self.assertNotEqual(scratch, self.base)
        self.assertFalse(scratch.exists())
        self.assertFalse(self.base.parent.exists())

    def test_sizes_exclude_directory_cycles_file_links_and_duplicate_hardlinks(self):
        self.output(self.base)
        content = self.base / "file"
        content.write_bytes(b"data")
        os.link(content, self.base / "second")
        (self.base / "source").symlink_to(self.workspace, target_is_directory=True)
        (self.base / "outside").symlink_to(self.downloads / "archive")
        (self.base / "dangling").symlink_to(self.base / "missing")
        size = (self.base / "DO_NOT_BUILD_HERE").stat().st_size + 4
        self.assertEqual(cache_info(self.workspace)["output_base"]["bytes"], size)

    def test_only_linux_sandbox_helper_can_be_unreadable_during_build(self):
        helper = self.base / "sandbox" / "inaccessibleHelperDir"
        helper.mkdir(parents=True)
        (helper.parent / "data").write_bytes(b"abcd")
        scandir = os.scandir

        def scan(path):
            if Path(path).name == helper.name:
                raise PermissionError(path)
            return scandir(path)

        with patch("tools.bazel.os.scandir", side_effect=scan):
            self.assertEqual(_file_bytes(self.base), 4)
            (self.base / helper.name).mkdir()
            with self.assertRaises(PermissionError):
                _file_bytes(self.base)

    def test_expunge_is_scoped_to_the_workspace_and_skips_an_empty_cache(self):
        clean_cache(self.workspace)
        self.run_bazel.assert_not_called()
        self.output(self.base)
        clean_cache(self.workspace)
        args = self.run_bazel.call_args.args[0]
        self.assertEqual(args[1:3], [f"--output_base={self.base}", "clean"])
        self.assertIn("--expunge", args)
        self.assertIn("--symlink_prefix=.sdk/bazel-", args)
        self.assertEqual(self.run_bazel.call_args.kwargs["cwd"], self.workspace)
        self.assertNotIn(str(self.downloads), args)

    def test_refuse_foreign_or_redirected_output_base(self):
        for path in (self.base.parent, self.base):
            path.parent.mkdir(exist_ok=True)
            path.symlink_to(self.downloads, target_is_directory=True)
            with self.subTest(path=path), self.assertRaises(ConfigError):
                clean_cache(self.workspace)
            path.unlink()
        self.base.mkdir()
        (self.base / "notes").write_text("keep me")
        with self.assertRaises(ConfigError):
            clean_cache(self.workspace)
        (self.base / "DO_NOT_BUILD_HERE").write_text(str(self.downloads))
        with self.assertRaises(ConfigError):
            bazel("build", "//:firmware", cwd=self.workspace)
        self.run_bazel.assert_not_called()
        self.assertEqual((self.base / "notes").read_text(), "keep me")

    def test_build_only_retires_legacy_links_from_this_checkout(self):
        former = self.output(self.workspace.parent / "old")
        current = self.output(self.base)
        (self.workspace / BAZEL_BIN).symlink_to(current / "bazel-out/config/bin")
        link = self.workspace / "bazel-bin"
        link.symlink_to(former / "bazel-out/config/bin")
        other = self.workspace / "bazel-out"
        other.symlink_to(self.downloads / "execroot/_main/bazel-out")
        regular = self.workspace / "bazel-testlogs"
        regular.write_text("keep")
        bazel("build", "//:firmware", cwd=self.workspace)
        self.assertFalse(link.is_symlink())
        self.assertTrue(other.is_symlink())
        self.assertEqual(regular.read_text(), "keep")
        self.assertTrue((former.parent.parent / "DO_NOT_BUILD_HERE").exists())

    def test_orphaned_links_are_cleared_without_starting_a_server(self):
        self.base.parent.mkdir()
        link = self.workspace / BAZEL_BIN
        link.symlink_to(self.base / "execroot/_main/bazel-out/config/bin")
        other = self.base.parent / "bazel-out"
        other.symlink_to(self.downloads)
        clean_cache(self.workspace)
        self.assertFalse(link.is_symlink())
        self.assertTrue(other.is_symlink())
        self.run_bazel.assert_not_called()
