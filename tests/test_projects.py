"""Check the standalone project contract for every example in the SDK."""

import contextlib
import io
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.config import ROOT, ConfigError, Resolver, read_yaml
from tools.project import Product, create_project, example_names

WORKSPACE_FILES = (".bazelrc", ".bazelversion", ".bazelignore", ".python-version")


def template_files(source):
    for folder, subdirs, files in source.walk():
        subdirs[:] = [
            name for name in subdirs if name != ".sdk" and folder / name != source / "build"
        ]
        for name in files:
            yield folder / name


class ProjectTests(unittest.TestCase):
    def setUp(self):
        folder = self.enterContext(tempfile.TemporaryDirectory())
        self.root = Path(folder).resolve()
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))

    def test_all_examples_are_editable_projects(self):
        names = sorted(
            folder.name
            for folder in ROOT.glob("examples/*")
            if folder.name != ".sdk"
            and (folder / "product.yaml").is_file()
            and not (folder / "MODULE.bazel").exists()
        )
        self.assertEqual(list(example_names()), names)
        for name in names:
            with self.subTest(example=name):
                source = ROOT / "examples" / name
                project = self.root / name
                create_project(project, name)
                self.assertEqual(Product.locate(str(project)), Product(project, ""))
                module = (project / "MODULE.bazel").read_text()
                sdk = ROOT if ROOT.drive != project.drive else Path(os.path.relpath(ROOT, project))
                self.assertIn(f'path = "{sdk.as_posix()}"', module)
                self.assertIn(
                    'use_repo_rule("@sifli_sdk//bazel:plan.bzl", "configure_product")', module
                )
                self.assertIn(f'name = "{name}_plan"', module)
                version = (project / ".python-version").read_text().strip()
                self.assertIn(f'python.toolchain(python_version = "{version}")', module)
                fragment = source / "deps.MODULE.bazel"
                self.assertEqual(
                    module.count('include("//:deps.MODULE.bazel")'), int(fragment.is_file())
                )
                if fragment.is_file():
                    local = project / fragment.name
                    self.assertEqual(local.read_bytes(), fragment.read_bytes())
                    self.assertFalse(local.samefile(fragment))
                build = (project / "BUILD.bazel").read_text()
                self.assertIn(f'load("@{name}_plan//:plan.bzl"', build)
                main = "main.cc" if name == "cpp" else "main.c"
                self.assertIn(f'"{main}"', build)
                self.assertNotIn("//examples/", build)
                self.assertTrue((project / main).is_file())
                for path in template_files(source):
                    if (
                        path.name == "ptab.yaml"
                        and path.parent.name == "generated"
                        and (path.parent.parent / "firmware.plan.json").is_file()
                    ):
                        continue
                    if path.name in {"runner.local.yaml", "binding.local.yaml"}:
                        continue
                    if path.is_file() and path.suffix in {".c", ".h", ".bzl", ".yaml", ".py"}:
                        local = project / path.relative_to(source)
                        self.assertEqual(local.read_bytes(), path.read_bytes())
                        self.assertFalse(local.samefile(path))
                for filename in WORKSPACE_FILES:
                    self.assertEqual(
                        (project / filename).read_bytes(), (ROOT / filename).read_bytes()
                    )

    def test_init_skips_the_workspace_cache(self):
        for filename in WORKSPACE_FILES:
            shutil.copyfile(ROOT / filename, self.root / filename)
        examples = self.root / "examples"
        for name in ("sample", ".sdk"):
            folder = examples / name
            folder.mkdir(parents=True)
            for filename in ("BUILD.bazel", "main.c", "product.yaml"):
                (folder / filename).touch()
        cache = examples / "sample/.sdk/bazel"
        cache.mkdir(parents=True)
        (cache / "cached.c").touch()
        project = self.root / "standalone"
        with patch("tools.project.ROOT", self.root):
            self.assertEqual(example_names(), ("sample",))
            create_project(project, "sample")
        self.assertFalse((project / ".sdk").exists())
        self.assertIn("/.sdk/", (project / ".gitignore").read_text().splitlines())
        self.assertIn(".sdk", (project / ".bazelignore").read_text().splitlines())

    def test_source_examples_follow_sdk_defaults_until_selected(self):
        for example, proxies in {
            "freertos": ["freertos"],
            "rtx": ["cmsis", "rtx5"],
            "sf32lb57_lcd_coremark": ["coremark"],
            "sf32lb57_lcd_gatt": ["bluetooth"],
            "sf32lb57_lcd_libc": ["picolibc"],
            "sf32lb57_lcd_lvgl_dpi": ["lvgl"],
            "sf32lb57_lcd_memory": ["tlsf"],
        }.items():
            with self.subTest(example=example):
                fragment = (ROOT / "examples" / example / "deps.MODULE.bazel").read_text()
                for proxy in proxies:
                    self.assertIn(f'{proxy} = use_extension("@sifli_sdk//', fragment)
                    self.assertIn(f"# {proxy}.release(", fragment)
                    self.assertIn(f"# {proxy}.local(", fragment)
                self.assertNotRegex(fragment, r"(?m)^\s*\w+\.(release|archive|local)\(")

    def test_init_by_part_uses_a_boardless_template(self):
        project = self.root / "chip app"
        create_project(project, part="SF32LB52JUD6")
        path = project / "product.yaml"
        product = read_yaml(path)
        self.assertNotIn("board", product)
        self.assertEqual(product["part"], "sf32lb52jud6")
        plan = Resolver().resolve(path).plan
        self.assertEqual(plan["soc"], "sf32lb52x")
        self.assertIn("app_entry", plan["images"]["app"]["components"])
        self.assertNotIn("//components/boards/", (project / "BUILD.bazel").read_text())
        main = (project / "main.c").read_text()
        self.assertNotIn("components/boards/", main)
        self.assertIn("sf_app_main", main)

    def test_init_rejects_ambiguous_or_invalid_targets_before_publish(self):
        project = self.root / "app"
        for options in (
            {"example": "nano", "part": "sf32lb52jud6"},
            {"part": "sf32lb52x"},
            {"part": "sf32lb57gyd7n6\nboard: sf32lb57-lcd"},
        ):
            with self.subTest(options=options), self.assertRaises(ConfigError):
                create_project(project, **options)
            self.assertFalse(project.exists())

    def test_shared_sources_are_local(self):
        project = self.root / "dual"
        create_project(project, "dual")
        main = project / "main.c"
        shared = ROOT / "components/blink/main.c"
        self.assertEqual(main.read_bytes(), shared.read_bytes())
        self.assertFalse(main.samefile(shared))
        self.assertIn('main = "main.c"', (project / "BUILD.bazel").read_text())

    def test_nested_workspace_does_not_become_a_builtin_example(self):
        project = self.root / "examples/custom"
        create_project(project, "freertos")
        with patch("tools.project.ROOT", self.root):
            self.assertNotIn("custom", example_names())
            self.assertEqual(Product.locate(str(project)).target, "//:firmware")

    def test_sdk_on_another_drive(self):
        project = self.root / "application"
        with patch("tools.project.os.path.relpath", side_effect=ValueError):
            create_project(project, "freertos")
        self.assertIn(f'path = "{ROOT.as_posix()}"', (project / "MODULE.bazel").read_text())

    def test_invalid_sources_never_publish_partial_workspaces(self):
        sample = self.root / "examples/sample"
        sample.mkdir(parents=True)
        (sample / "BUILD.bazel").touch()
        (sample / "product.yaml").touch()
        target = self.root / "standalone"
        with patch("tools.project.ROOT", self.root):
            with self.assertRaisesRegex(ConfigError, "unknown SDK example"):
                create_project(target, "../sample")
            with self.assertRaisesRegex(ConfigError, "inside the source"):
                create_project(sample / "nested", "sample")
            with self.assertRaisesRegex(ConfigError, "main.c"):
                create_project(target, "sample")
        self.assertFalse(target.exists())
        self.assertEqual(list(self.root.iterdir()), [self.root / "examples"])
