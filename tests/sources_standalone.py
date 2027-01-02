"""Exercise independent third-party selections in one standalone Bzlmod workspace.

Run after SDK activation with python3 -m unittest discover -s tests -p sources_standalone.py
"""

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

FIXTURE = Path(__file__).parent / "fixtures" / "sources"


class StandaloneSourcesTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.project = self.root / "app"
        create_project(self.project, "sf32lb57_lcd_memory")
        self.addCleanup(bazel, "shutdown", cwd=self.project)

    def build(self, *examples):
        targets = [
            name if name.startswith("@") else f"@sifli_sdk//examples/{name}:firmware"
            for name in examples
        ]
        try:
            bazel("build", "//:firmware", *targets, cwd=self.project, log=True)
        except subprocess.CalledProcessError as exc:
            self.fail(exc.stdout)
        with (self.project / BAZEL_BIN / "firmware_app.elf").open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            return {symbol.name for symbol in symbols.iter_symbols()}

    def test_mixed_sources(self):
        baseline = self.build()
        original = {"vTaskStartScheduler", "tlsf_memalign"}
        for symbol in original:
            self.assertIn(symbol, baseline)

        # Reuse the two fetched trees without relying on Bzlmod's canonical repo names.
        external = self.project / BAZEL_OUTPUT_BASE / "external"
        (tasks,) = external.glob("*/tasks.c")
        (tlsf,) = external.glob("*/tlsf.c")
        (pico_header,) = external.glob("*/include/picolibc.h")
        installed_header = pico_header.resolve()
        unmodified = installed_header.read_bytes()
        (self.project / "sysroot.patch").write_text(
            "--- a/include/picolibc.h\n+++ b/include/picolibc.h\n"
            "@@ -1,1 +1,2 @@\n+/* Private sysroot */\n /*\n"
        )
        kernel = self.root / "kernel"
        shutil.copytree(tasks.parent, kernel)
        header = kernel / "include/task.h"
        checkout = header.read_bytes()

        # The SDK allocator release includes the alignment fix. Preserve it in our fork.
        self.assertIn("tlsf_memalign(tlsf, _Alignof(max_align_t), size)", tlsf.read_text())
        archive = self.root / "heap.tar.gz"
        with tarfile.open(archive, "w:gz") as package:
            package.add(tlsf, arcname="fork/allocator.c")
            package.add(tlsf.with_name("tlsf.h"), arcname="fork/tlsf.h")
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        for filename in ("allocator.BUILD.bazel", "scheduler.patch"):
            shutil.copyfile(FIXTURE / filename, self.project / filename)

        # The memory example already declares the tlsf proxy in its included module.
        with (self.project / "deps.MODULE.bazel").open("a") as deps:
            deps.write(f"""
tlsf.archive(
    url = "{archive.as_uri()}",
    sha256 = "{digest}",
    strip_prefix = "fork",
    build_file = "//:allocator.BUILD.bazel",
)
freertos = use_extension("@sifli_sdk//components/freertos:extensions.bzl", "freertos")
freertos.local(path = "../kernel", patches = ["//:scheduler.patch"])

cmsis = use_extension("@sifli_sdk//components/cmsis:extensions.bzl", "cmsis")
cmsis.release(version = "6.4.0")
rtx5 = use_extension("@sifli_sdk//components/rtx5:extensions.bzl", "rtx5")
rtx5.release(version = "5.9.1")
coremark = use_extension("@sifli_sdk//components/coremark:extensions.bzl", "coremark")
coremark.release(version = "1.02")
bluetooth = use_extension("@sifli_sdk//components/bluetooth:extensions.bzl", "bluetooth")
bluetooth.release(version = "a057d208d7395567ed1bd8cbca8d29cc9b5df255")
cherryusb = use_extension("@sifli_sdk//components/cherryusb:extensions.bzl", "cherryusb")
cherryusb.release(version = "1.7.0")
picolibc = use_extension("@sifli_sdk//toolchains:picolibc.bzl", "picolibc")
picolibc.release(version = "1.8.12", patches = ["//:sysroot.patch"])
""")
        # Exercise both consumers of SiFli-Bluetooth, CherryUSB and the separate CMSIS + RTX ports.
        mixed = self.build(
            "rtx",
            "sf32lb57_lcd_coremark",
            "sf32lb57_lcd_ble",
            "sf32lb57_lcd_gatt",
            "@sifli_sdk//components/flash_stub/sf32lb57_usb:firmware",
        )
        self.assertEqual(header.read_bytes(), checkout, "local patch modified the checkout")
        self.assertEqual(installed_header.read_bytes(), unmodified)
        self.assertEqual(pico_header.read_bytes(), b"/* Private sysroot */\n" + unmodified)
        for symbol in original:
            self.assertIn("fork_" + symbol, mixed)
            self.assertNotIn(symbol, mixed)
