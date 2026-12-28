"""Exercise final firmware publication and cleanup with Bazel-style product output trees."""

import json
import tempfile
import unittest
from pathlib import Path

from tools.artifacts import clean_artifacts, publish_artifacts
from tools.config import ConfigError


class ArtifactTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.source = self.root / "bazel-bin"
        self.source.mkdir()
        self.output = self.root / "project/build"

    def product(self, *images, nor=False):
        plan = {"format": 1, "images": {name: {} for name in images}}
        if nor:
            plan["ptab"] = {"bindings": {"otadata": "records"}}
            files = {"flash.json", "ftab.bin", "generated/ptab.yaml", "otadata.bin"}
        else:
            plan["bundle_size"] = 65536
            files = {"firmware.bin", "firmware.manifest.json"}
        for name in images:
            files.update([f"{name}.bin", f"firmware_{name}.elf"])
        for name in files:
            path = self.source / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(name.encode())
        (self.source / "firmware.plan.json").write_text(json.dumps(plan))
        return files | {"firmware.plan.json"}

    def contents(self):
        return {
            path.relative_to(self.output).as_posix(): path.read_bytes()
            for path in self.output.rglob("*")
            if path.is_file()
        }

    def test_sram_copies_only_final_files_and_dereferences_elf(self):
        files = self.product("hcpu", "lcpu")
        for extra in ("unrelated.bin", "firmware_hcpu.c", "hcpu.ld", "flash.json"):
            (self.source / extra).touch()
        elf = self.source / "firmware_hcpu.elf"
        linked = self.root / "firmware_hcpu_linked"
        elf.rename(linked)
        elf.symlink_to(linked)
        publish_artifacts(self.source, self.output)
        self.assertEqual(
            self.contents(), {name: (self.source / name).read_bytes() for name in files}
        )
        self.assertFalse((self.output / elf.name).is_symlink())
        self.assertFalse((self.output / elf.name).samefile(linked))

    def test_switching_products_removes_only_stale_outputs(self):
        nor = self.product("app", "bootloader", "lcpu", nor=True)
        (self.source / "generated/ptab.h").touch()
        publish_artifacts(self.source, self.output)
        self.assertEqual(set(self.contents()), nor)
        extras = {"notes.bin", "generated/custom.h"}
        for name in extras:
            (self.output / name).write_text("keep")
        sram = self.product("app")
        (self.source / "app.bin").write_bytes(b"replacement")
        publish_artifacts(self.source, self.output)
        self.assertEqual(set(self.contents()), sram | extras)
        self.assertEqual(self.contents()["app.bin"], b"replacement")
        for name in extras:
            self.assertEqual(self.contents()[name], b"keep")

    def test_missing_input_leaves_the_previous_publication_intact(self):
        self.product("app")
        publish_artifacts(self.source, self.output)
        previous = self.contents()
        self.product("app", "bootloader", nor=True)
        (self.source / "app.bin").write_bytes(b"new")
        (self.source / "bootloader.bin").unlink()
        with self.assertRaises(FileNotFoundError):
            publish_artifacts(self.source, self.output)
        self.assertEqual(self.contents(), previous)
        self.assertEqual({path.name for path in self.output.iterdir()}, set(previous))

    def test_unrelated_files_and_symlinks_block_publication(self):
        self.product("app")
        publish_artifacts(self.source, self.output)
        self.product("app", "bootloader", nor=True)
        (self.source / "app.bin").write_bytes(b"new")
        for name in ("flash.json", "generated"):
            conflict = self.output / name
            conflict.write_bytes(b"keep")
            with self.subTest(name=name), self.assertRaises(ConfigError):
                publish_artifacts(self.source, self.output)
            self.assertEqual(conflict.read_bytes(), b"keep")
            conflict.unlink()
            conflict.symlink_to(self.source / name)
            with self.subTest(symlink=name), self.assertRaises(ConfigError):
                publish_artifacts(self.source, self.output)
            conflict.unlink()
        self.assertEqual(self.contents()["app.bin"], b"app.bin")

    def test_bad_previous_plan_cannot_remove_files_outside_the_build(self):
        self.product("app")
        self.output.mkdir(parents=True)
        outside = self.output.parent / "keep.bin"
        outside.write_bytes(b"keep")
        for raw in ("{", '{"format":1, "images":{"../keep":{}}, "bundle_size":32}'):
            (self.output / "firmware.plan.json").write_text(raw)
            with self.subTest(raw=raw), self.assertRaises(ConfigError):
                publish_artifacts(self.source, self.output)
            with self.subTest(clean=raw), self.assertRaises(ConfigError):
                clean_artifacts(self.output)
            self.assertEqual(outside.read_bytes(), b"keep")

    def test_clean_preserves_unrelated_files_and_nested_builds(self):
        for nor in (False, True):
            with self.subTest(nor=nor):
                owned = self.product("app", "bootloader" if nor else "lcpu", nor=nor)
                publish_artifacts(self.source, self.output)
                publish_artifacts(self.source, self.output / "other")
                (self.output / "generated").mkdir(exist_ok=True)
                for extra in ("notes.bin", "generated/custom.h"):
                    (self.output / extra).write_bytes(b"keep")
                (self.output / "app.bin").unlink()
                previous = self.contents()
                self.assertEqual(clean_artifacts(self.output), len(owned) - 1)
                self.assertEqual(
                    self.contents(), {k: v for k, v in previous.items() if k not in owned}
                )
                self.assertEqual(clean_artifacts(self.output), 0)
                self.assertEqual(clean_artifacts(self.output / "other"), len(owned))

    def test_clean_without_a_plan_is_a_noop(self):
        self.assertEqual(clean_artifacts(self.output), 0)
        self.assertFalse(self.output.exists())
        self.output.mkdir(parents=True)
        (self.output / "firmware.bin").touch()
        self.assertEqual(clean_artifacts(self.output), 0)
        self.assertTrue((self.output / "firmware.bin").is_file())

    def test_cleanup_cannot_follow_a_directory_alias(self):
        files = self.product("app")
        publish_artifacts(self.source, self.output)
        alias = self.root / "link"
        alias.symlink_to(self.output.parent, target_is_directory=True)
        for path in (alias / "build", self.root / "missing/../link/build"):
            with self.subTest(path=path), self.assertRaises(ConfigError):
                clean_artifacts(path)
            self.assertEqual(set(self.contents()), files)

    def test_clean_preflights_all_paths_before_removing_anything(self):
        self.product("app", nor=True)
        publish_artifacts(self.source, self.output)
        previous = self.contents()
        for name in ("firmware.plan.json", "app.bin", "generated/ptab.yaml", "generated"):
            path = self.output / name
            saved = path.rename(self.output / "saved")
            path.symlink_to(self.source / name, target_is_directory=saved.is_dir())
            with self.subTest(name=name), self.assertRaises(ConfigError):
                clean_artifacts(self.output)
            self.assertTrue(path.is_symlink())
            path.unlink()
            saved.rename(path)
            self.assertEqual(self.contents(), previous)
        (self.output / "app.bin").unlink()
        (self.output / "app.bin").mkdir()
        with self.assertRaises(ConfigError):
            clean_artifacts(self.output)
        self.assertTrue((self.output / "firmware.plan.json").exists())

    def test_output_must_be_separate_from_bazel_outputs(self):
        self.product("app")
        alias = self.root / "alias"
        alias.symlink_to(self.source, target_is_directory=True)
        for path in (self.source, self.source.parent, self.source / "child", alias):
            with self.subTest(path=path), self.assertRaises(ConfigError):
                publish_artifacts(self.source, path)
