"""Build independent applications against one SDK installation with real Bazel."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools import sdk_env
from tools.bazel import BAZEL_OUTPUT_BASE, bazel, clean_cache
from tools.project import create_project


class SharedToolchainTest(unittest.TestCase):
    def build(self, project, compiler):
        try:
            bazel("build", "//:firmware", cwd=project, toolchain=compiler, log=True)
        except subprocess.CalledProcessError as exc:
            self.fail(exc.stdout)

    def test_independent_workspaces_share_compilers_and_sysroot(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        home = Path(os.environ.get("SIFLI_SDK_TOOLS_PATH", "~/.sifli")).expanduser()
        host = sdk_env.host_key()
        gcc = sdk_env.resolve_tool("gcc", host)
        pico = sdk_env.resolve_tool("picolibc", host)
        packages = [gcc]
        if host in sdk_env.LOCK["tools"]["atfe"]["assets"]:
            atfe = sdk_env.resolve_tool("atfe", host)
            if atfe.directory(home).exists():
                packages.append(atfe)

        # A bare tools root must fail with an installation hint even if Bazel has
        # cached the original release archives from an unrelated workspace.
        first, second = temp / "first", temp / "second"
        for project in (first, second):
            create_project(project, "minimal")
            self.addCleanup(clean_cache, project)
        # Explicitly selecting the installed release must share the default sysroot.
        with (second / "MODULE.bazel").open("a") as module:
            module.write(
                '\npicolibc = use_extension("@sifli_sdk//toolchains:picolibc.bzl", "picolibc")\n'
                f'picolibc.release(version = "{pico.version}")\n'
            )
        with self.assertRaises(subprocess.CalledProcessError) as caught:
            bazel(
                "build",
                "//:firmware",
                f"--repo_env=SIFLI_SDK_TOOLS_PATH={temp / 'empty'}",
                cwd=first,
                toolchain="gcc",
                log=True,
            )
        self.assertIn("install.ps1" if os.name == "nt" else "install.sh", caught.exception.stdout)

        for project in (first, second):
            external = project / BAZEL_OUTPUT_BASE / "external"
            for compiler in packages:
                self.build(project, compiler.name)
                # Compare the actual files, independent of Bazel's canonical repository names.
                driver = compiler.compiler(compiler.directory(home))
                (linked,) = external.glob("*/bin/" + driver.name)
                self.assertTrue(linked.samefile(driver), linked)
                (header,) = external.glob("*/include/stdio.h")
                self.assertTrue(header.samefile(pico.directory(home) / "include/stdio.h"))
                for abi in ("v8-m.main+fp/hard", "v8-m.main/nofp"):
                    library = Path("lib/thumb") / abi / "libc.a"
                    self.assertTrue(
                        (header.parents[1] / library).samefile(pico.directory(home) / library)
                    )
        clean_cache(first)
        self.assertFalse((first / BAZEL_OUTPUT_BASE).exists())
        for compiler in packages:
            self.assertTrue(compiler.compiler(compiler.directory(home)).is_file())
        self.build(second, "gcc")
