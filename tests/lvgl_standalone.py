"""Opt-in Bzlmod integration test using a disposable standalone SF32LB57-LCD application.

Run from the SDK root after activation with
python3 -m unittest discover -s tests -p lvgl_standalone.py
"""

import contextlib
import hashlib
import shutil
import subprocess
import tarfile
import tempfile
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile

from tools.bazel import BAZEL_BIN, BAZEL_OUTPUT_BASE, bazel
from tools.project import create_project

FIXTURE = Path(__file__).parent / "fixtures" / "lvgl"
EXTENSION = '\nlvgl = use_extension("@sifli_sdk//components/lvgl:extensions.bzl", "lvgl")\n'
OVERRIDES = 'build_file = "//:fork.BUILD.bazel", patches = ["//:app.patch"]'


def write_if_changed(path, text):
    # Exercise incremental repository invalidation with only one input changed.
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


class StandaloneLvglTest(unittest.TestCase):
    def setUp(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.project = temp / "app"
        create_project(self.project, "sf32lb57_lcd_lvgl")
        self.module = self.project / "MODULE.bazel"
        self.default = self.module.read_text()
        self.main = self.project / "main.c"
        self.source = self.main.read_text()
        self.patch = self.project / "app.patch"
        self.fork = temp / "lvgl"
        # Use the same application and hardware plan in both image configurations.
        custom = self.project / "custom"
        (custom / "config").mkdir(parents=True)
        shutil.copyfile(FIXTURE / "lv_conf.h", custom / "config" / "lv_conf.h")
        self.build = custom / "BUILD.bazel"
        shutil.copyfile(FIXTURE / "custom.BUILD.bazel", self.build)

        # Shut down the private server before deleting the temporary output base.
        self.addCleanup(bazel, "shutdown", cwd=self.project)

    def build_pair(self, selection="", *, error=None):
        write_if_changed(
            self.module, self.default + (EXTENSION + selection + "\n" if selection else "")
        )
        targets = ["//:firmware", "//custom:firmware"]
        if error:
            with self.assertRaises(subprocess.CalledProcessError) as failure:
                bazel("build", *targets, "--nobuild", cwd=self.project, log=True)
            self.assertIn(error, failure.exception.stdout)
            return
        try:
            bazel("build", *targets, cwd=self.project, log=True)
        except subprocess.CalledProcessError as exc:
            self.fail(exc.stdout)
        for package, kib in (("", 64), ("custom", 48)):
            path = self.project / BAZEL_BIN / package / "firmware_app.elf"
            with path.open("rb") as stream:
                table = ELFFile(stream).get_section_by_name(".symtab")
                pools = [
                    symbol["st_size"]
                    for symbol in table.iter_symbols()
                    if "work_mem_int" in symbol.name.split(".")
                ]
                self.assertEqual(pools, [kib * 1024], path)
                self.assertEqual(
                    bool(table.get_symbol_by_name("lv_font_montserrat_18")), bool(package), path
                )

    def prepare_fork(self):
        # Reuse the fetched SDK source without relying on its canonical Bzlmod repo name.
        external = self.project / BAZEL_OUTPUT_BASE / "external"
        (version,) = external.glob("*/lv_version.h")
        upstream = version.parent
        shutil.copytree(upstream / "src", self.fork / "src")
        for header in upstream.glob("*.h"):
            shutil.copyfile(header, self.fork / header.name)
        # A propagated define proves Bazel actually loaded the application-owned BUILD.
        overlay = (upstream / "BUILD.bazel").read_text()
        (self.project / "fork.BUILD.bazel").write_text(
            overlay.replace('name = "headers",', 'name = "headers", defines = ["APP_BUILD=1"],')
        )
        self.probe = self.fork / "src/misc/fork.h"
        self.probe.write_text("#define FORK_PATCH 0\n#define FORK_EDIT 0\n")
        archive = self.fork.with_suffix(".tar.gz")
        with tarfile.open(archive, "w:gz") as package:
            package.add(self.fork, arcname="fork")
        with archive.open("rb") as stream:
            sha = hashlib.file_digest(stream, "sha256").hexdigest()
        return f'url = "{archive.as_uri()}", strip_prefix = "fork"', sha

    def check_fork(self, selection, *, patched=0, edit=0):
        original = f"#define FORK_PATCH 0\n#define FORK_EDIT {edit}\n"
        write_if_changed(self.probe, original)
        write_if_changed(
            self.patch,
            f"""--- a/src/misc/fork.h
+++ b/src/misc/fork.h
@@ -1,1 +1,1 @@
-#define FORK_PATCH 0
+#define FORK_PATCH {patched}
""",
        )
        self.main.write_text(
            self.source
            + f"""
#include "src/misc/fork.h"
_Static_assert(FORK_PATCH == {patched} && FORK_EDIT == {edit}, "Incorrect fork revision");
#if defined(APP_BUILD) != {int(bool(patched))}
#error Incorrect BUILD overlay
#endif
"""
        )
        self.build_pair(selection)
        self.assertEqual(self.probe.read_text(), original, "patch modified the checkout")

    def test_source_and_image_selection(self):
        # Test the headers seen by the application independently of the LVGL binary.
        self.source += """
#if LV_FONT_MONTSERRAT_18
_Static_assert(LV_MEM_SIZE == 48U * 1024U && !LV_FONT_MONTSERRAT_20, "Incorrect custom profile");
#else
_Static_assert(LV_MEM_SIZE == 64U * 1024U && LV_FONT_MONTSERRAT_20, "Incorrect default profile");
#endif
"""
        self.main.write_text(
            self.source
            + """
_Static_assert(LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR == 4 && LVGL_VERSION_PATCH == 0,
               "Incorrect default release");
"""
        )
        self.build_pair()
        archive, sha = self.prepare_fork()

        shutil.copyfile(FIXTURE / "release.patch", self.patch)
        self.main.write_text(
            self.source
            + """
_Static_assert(APP_BUILD && LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR == 3 &&
               LVGL_VERSION_PATCH == 7, "Incorrect patched release");
"""
        )
        self.build_pair(f'lvgl.release(version = "9.3.0", {OVERRIDES})')

        self.check_fork(f'lvgl.archive({archive}, sha256 = "{sha}", {OVERRIDES})', patched=1)
        self.check_fork('lvgl.local(path = "../lvgl")')
        # A checkout also used as a Bazel workspace can have circular convenience symlinks.
        (self.fork / ".sdk").mkdir()
        with contextlib.suppress(OSError, NotImplementedError):
            (self.fork / ".sdk/bazel-lvgl").symlink_to(self.fork, target_is_directory=True)
            (self.fork / "bazel-lvgl").symlink_to(self.fork, target_is_directory=True)
        local = f'lvgl.local(path = "../lvgl", {OVERRIDES})'
        self.check_fork(local, patched=1)
        self.check_fork(local, patched=2)
        self.check_fork(local, patched=2, edit=1)

        release = 'lvgl.release(version = "9.3.0")'
        for other in (release, local, f'lvgl.archive({archive}, sha256 = "{sha}")'):
            with self.subTest(second_selection=other):
                self.build_pair(
                    f"{release}\n{other}", error="Only the root module may select one LVGL source"
                )
        self.build_pair('lvgl.release(version = "9.0.99")', error="Unknown LVGL release 9.0.99")
        self.build_pair(
            'lvgl.local(path = "../missing")', error="does not exist or is not a directory"
        )
        self.build_pair('lvgl.local(path = "")', error="Invalid local source directory")
        self.build_pair(
            'lvgl.archive(url = "file:///unused.tar.gz", sha256 = "bad")',
            error="Expected a 64-digit hexadecimal sha256",
        )
        bad_sha = "0" * 64
        self.build_pair(f'lvgl.archive({archive}, sha256 = "{bad_sha}")', error="Checksum was")
        self.build.write_text(self.build.read_text().replace('"lvgl":', '"typo":'))
        self.build_pair(error="Unknown component configuration typo")
