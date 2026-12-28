"""Exercise the real installation and activation scripts with tiny offline assets."""

import hashlib
import io
import json
import os
import shutil
import subprocess
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from tools import sdk_env as sdk


def executable_archive(path, name, script):
    with tarfile.open(path, "w:xz") as tar:
        member = tarfile.TarInfo(name)
        member.mode = 0o755
        member.size = len(script)
        tar.addfile(member, io.BytesIO(script))


class HostToolsTest(unittest.TestCase):
    def test_missing_schema_never_fetches_offline(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(sdk, "ROOT", Path(tmp)):
            (sdk.ROOT / ".git").mkdir()
            with (
                patch("subprocess.run") as run,
                self.assertRaisesRegex(sdk.SetupError, "git submodule update"),
            ):
                sdk.prepare_schema(offline=True)
            run.assert_not_called()

    def test_profiles_use_pinned_tools(self):
        self.assertNotIn("version", sdk.LOCK["tools"]["bazel"])
        for host in sdk.LOCK["tools"]["bazel"]["assets"]:
            with self.subTest(host=host):
                default = sdk.profile_tools(host, "default")
                self.assertEqual(
                    [tool.name for tool in default], ["bazel", "sftool", "gcc", "picolibc"]
                )
                bazel, sftool, gcc, pico = default
                self.assertEqual(sdk.profile_tools(host, "build"), [bazel, gcc, pico])
                self.assertEqual(bazel.version, sdk.BAZEL)
                filename = f"bazel-{sdk.BAZEL}-{host}"
                if host.startswith("windows-"):
                    filename += ".exe"
                self.assertEqual(bazel.filename, filename)
                self.assertEqual(
                    bazel.url(None), f"https://releases.bazel.build/{sdk.BAZEL}/release/{filename}"
                )
                self.assertEqual(
                    bazel.url("https://mirror/"),
                    f"https://mirror/bazelbuild/bazel/releases/download/{sdk.BAZEL}/{filename}",
                )
                self.assertEqual(bazel.sha256, bazel.executable_sha256)
                self.assertRegex(sftool.executable_sha256, r"^[0-9a-f]{64}$")
        with self.assertRaisesRegex(sdk.SetupError, "No pinned"):
            sdk.profile_tools("unknown", "default")

    def test_toolchain_assets_cover_supported_hosts(self):
        for host in sdk.LOCK["tools"]["bazel"]["assets"]:
            with self.subTest(host=host):
                default = sdk.profile_tools(host, "default")
                _, _, gcc, pico = default
                self.assertEqual((gcc.name, gcc.platform), ("gcc", host))
                self.assertEqual((pico.name, pico.platform), ("picolibc", "any"))
                windows = host.startswith("windows-")
                self.assertEqual(gcc.compiler(Path()).suffix == ".exe", windows)
                if windows:
                    with self.assertRaisesRegex(sdk.SetupError, "No pinned atfe"):
                        sdk.profile_tools(host, "default", with_atfe=True)
                else:
                    atfe = sdk.resolve_tool("atfe", host)
                    self.assertEqual((atfe.name, atfe.platform), ("atfe", host))
                    self.assertEqual(atfe.filename.endswith(".dmg"), host.startswith("darwin-"))
                    self.assertIn(atfe.version, atfe.strip_prefix)
                    default.append(atfe)
                    self.assertEqual(sdk.profile_tools(host, "default", with_atfe=True), default)
                for tool in default:
                    self.assertRegex(tool.sha256, r"^[0-9a-f]{64}$")
                    if tool.name != "bazel":
                        url = tool.url(None)
                        self.assertNotIn("{version}", url)
                        self.assertTrue(url.startswith("https://github.com/"))
                        self.assertTrue(url.endswith("/" + tool.filename))
                        self.assertEqual(
                            tool.url("https://mirror/"), url.replace("github.com", "mirror")
                        )

    def test_bad_download_never_replaces_cached_file(self):
        with tempfile.TemporaryDirectory() as folder:
            cache = Path(folder)
            tool = sdk.resolve_tool("bazel", "darwin-arm64")
            original = cache / "dist" / tool.filename
            original.parent.mkdir()
            original.write_bytes(b"cached")
            with (
                patch("urllib.request.urlopen", return_value=io.BytesIO(b"wrong")) as download,
                patch("sys.stderr", new=io.StringIO()),
            ):
                with self.assertRaisesRegex(sdk.SetupError, "offline artifact"):
                    sdk.cached_file(tool, cache, True, None)
                download.assert_not_called()
                with self.assertRaisesRegex(sdk.SetupError, "SHA-256 mismatch"):
                    sdk.cached_file(tool, cache, False, None)
            self.assertEqual(original.read_bytes(), b"cached")
            self.assertEqual(list(original.parent.iterdir()), [original])

    def test_zip_extracts_only_the_named_executable(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with zipfile.ZipFile(root / "tool.zip", "w") as archive:
                archive.writestr("folder/sftool.exe", b"tool")
                archive.writestr("stray", b"ignore")
            sdk.unpack(root / "tool.zip", root / "sftool.exe")
            self.assertEqual((root / "sftool.exe").read_bytes(), b"tool")
            self.assertFalse((root / "stray").exists())

    def test_atfe_copy_failure_detaches_the_private_volume(self):
        with tempfile.TemporaryDirectory() as folder, patch("subprocess.run") as run:
            staging = Path(folder)
            run.side_effect = [None, subprocess.CalledProcessError(1, "ditto"), None]
            with self.assertRaises(subprocess.CalledProcessError):
                sdk.unpack_tree(staging / "atfe.dmg", staging, "ATfE")
            attach, copy, detach = (call.args[0] for call in run.call_args_list)
            volume = attach[attach.index("-mountpoint") + 1]
            self.assertEqual(attach[1], "attach")
            self.assertIn("-readonly", attach)
            self.assertEqual(copy[1], volume / "ATfE")
            self.assertEqual(detach[1], "detach")
            self.assertEqual(detach[-1], volume)


@unittest.skipIf(os.name == "nt", "POSIX shell scripts")
class ShellTest(unittest.TestCase):
    def test_tree_digest_tracks_links_and_executable_permissions(self):
        root = self.base / "toolchain"
        root.mkdir()
        driver = root / "clang-23"
        driver.write_bytes(b"compiler")
        link = root / "clang"
        link.symlink_to(driver.name)
        before = sdk.tree_digest(root)
        driver.chmod(0o755)
        executable = sdk.tree_digest(root)
        self.assertNotEqual(before, executable)
        link.unlink()
        link.symlink_to("missing")
        self.assertNotEqual(executable, sdk.tree_digest(root))

    def setUp(self):
        sandbox = tempfile.TemporaryDirectory()
        self.addCleanup(sandbox.cleanup)
        self.base = Path(sandbox.name).resolve()
        self.root = self.base / "SDK's $(touch unexpected)"
        self.home = self.base / "custom tools"
        (self.root / "tools").mkdir(parents=True)
        marker = (
            self.root / "components/silicon_schema/upstream/common/schema/chip-series.schema.json"
        )
        marker.parent.mkdir(parents=True)
        marker.write_text("{}")
        for name in (
            "install.sh",
            "export.sh",
            ".python-version",
            ".bazelversion",
            "tools/sdk_env.py",
        ):
            shutil.copy2(sdk.ROOT / name, self.root / name)
        (self.root / "pyproject.toml").write_text(
            '[project]\nname = "test-sdk"\nversion = "1.2.3"\n'
            f'requires-python = "=={sdk.PYTHON}.*"\n'
        )
        entry = self.root / "sdk.py"
        entry.write_text("#!/usr/bin/env python3\nimport sys\nprint(sys.prefix)\n")
        entry.chmod(0o755)
        self.dist = self.base / "cache/dist"
        self.dist.mkdir(parents=True)
        self.host = sdk.host_key()
        self.make_tools()
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("SIFLI_SDK")}
        self.env.pop("VIRTUAL_ENV", None)
        self.env.update(
            SIFLI_SDK_TOOLS_PATH=str(self.home),
            SIFLI_SDK_CACHE_PATH=str(self.dist.parent),
            UV_OFFLINE="1",
            FIXTURE=str(self.root),
        )
        self.invoke("uv", "lock", "--offline", "--directory", self.root)

    def make_tools(self):
        self.bazel = self.dist / f"bazel-{sdk.BAZEL}-{self.host}"
        self.bazel.write_text(f"#!/bin/sh\necho bazel {sdk.BAZEL}\n")
        sf = b"#!/bin/sh\necho sftool 1.0\n"
        archive = self.dist / "test.tar.xz"
        executable_archive(archive, "dir/sftool", sf)
        tools = {
            "bazel": {
                "kind": "executable",
                "assets": {
                    self.host: {
                        "url": "https://releases.bazel.build/{version}/release/bazel-{version}-"
                        + self.host,
                        "sha256": sdk.digest(self.bazel),
                    }
                },
            },
            "sftool": {
                "kind": "executable",
                "version": "1.0",
                "assets": {
                    self.host: {
                        "url": "https://github.com/owner/sftool/releases/download/1.0/"
                        + archive.name,
                        "sha256": sdk.digest(archive),
                        "executable_sha256": hashlib.sha256(sf).hexdigest(),
                    }
                },
            },
        }
        gcc = self.dist / "gcc.tar.xz"
        executable_archive(gcc, "bin/arm-none-eabi-gcc", b"#!/bin/sh\necho gcc 1.0\n")
        atfe = self.dist / "atfe.tar.xz"
        executable_archive(atfe, "arm/bin/clang", b"#!/bin/sh\necho clang version 1.0\n")
        pico = self.dist / "picolibc.zip"
        with zipfile.ZipFile(pico, "w") as archive:
            archive.writestr("sysroot/include/stdio.h", "/* stdio */")
            for abi in ("v8-m.main+fp/hard", "v8-m.main/nofp"):
                for lib in ("libc.a", "libm.a"):
                    archive.writestr(f"sysroot/lib/thumb/{abi}/{lib}", lib)
            archive.writestr("other/unused", "outside the sysroot")

        def add(name, path, host, prefix=""):
            sha = sdk.digest(path)
            asset = {
                "url": "https://github.com/owner/repo/releases/download/v1/" + path.name,
                "sha256": sha,
            }
            if prefix:
                asset["strip_prefix"] = prefix
            tools[name] = {
                "kind": "toolchain",
                "version": "1.0",
                "assets": {host: asset},
            }
            return self.home / "next/toolchains" / host / f"{name}-1.0-{sha[:12]}"

        self.gcc = add("gcc", gcc, self.host)
        self.atfe = add("atfe", atfe, self.host, "arm")
        self.pico = add("picolibc", pico, "any", "sysroot")
        self.manifest = self.root / "tools/tools.json"
        self.manifest.write_text(json.dumps({"profiles": sdk.LOCK["profiles"], "tools": tools}))

    def invoke(self, *args, success=True):
        run = subprocess.run(
            args, check=False, cwd=self.base, env=self.env, capture_output=True, text=True
        )
        self.assertEqual(run.returncode == 0, success, run.stdout + run.stderr)
        return run

    def test_bazel_version_comes_from_the_checkout(self):
        (self.root / ".bazelversion").write_text("99.0.1\n")
        preview = self.invoke(self.root / "install.sh", "--dry-run")
        self.assertIn("bazel 99.0.1", preview.stdout)
        self.assertIn("bazel-99.0.1-", preview.stdout)
        self.assertFalse(self.home.exists())

    def test_profile_controls_install_check_and_export(self):
        manifest = json.loads(self.manifest.read_text())
        manifest["profiles"]["custom"] = ["atfe", "sftool"]
        self.manifest.write_text(json.dumps(manifest))
        install = self.root / "install.sh"
        preview = self.invoke(install, "--profile", "custom", "--with-atfe", "--dry-run")
        self.assertEqual(preview.stdout.count(str(self.atfe)), 1)
        self.assertLess(preview.stdout.index("atfe 1.0"), preview.stdout.index("sftool 1.0"))
        self.invoke(install, "--profile", "custom", "--offline")
        self.invoke(install, "--profile", "custom", "--check")
        self.assertTrue((self.atfe / "bin/clang").is_file())
        self.assertFalse(self.gcc.exists())
        self.assertFalse(self.pico.exists())
        self.assertFalse(list(self.home.rglob("bazel")))
        self.invoke(
            "bash",
            "-ec",
            r"""
            source "$FIXTURE/export.sh" --profile custom -t atfe
            test "$SIFLI_SDK_PROFILE" = custom
            test "$(sftool --version)" = 'sftool 1.0'
            """,
        )
        (self.atfe / "bin/clang").unlink()
        self.invoke(install, "--profile", "custom", "--check", success=False)
        self.invoke("bash", "-c", 'source "$FIXTURE/export.sh" --profile custom', success=False)

    def test_invalid_profile_fails_before_installation(self):
        install = self.root / "install.sh"
        unknown = self.invoke(install, "--profile", "missing-profile", success=False)
        self.assertIn("missing-profile", unknown.stderr)
        manifest = json.loads(self.manifest.read_text())
        for names, error in (
            (["bazel", "missing-tool"], "missing-tool"),
            (["bazel", "bazel"], "Duplicate tool"),
            ("bazel", "Expected a list"),
        ):
            with self.subTest(names=names):
                manifest["profiles"]["build"] = names
                self.manifest.write_text(json.dumps(manifest))
                failed = self.invoke(install, "--profile", "build", "--offline", success=False)
                self.assertIn(error, failed.stderr)
                self.assertNotIn("Traceback", failed.stderr)
                self.assertFalse(self.home.exists())

    def test_activate_from_project_and_switch_profiles(self):
        # Bazel may run in another directory after activation.
        self.env["SIFLI_SDK_TOOLS_PATH"] = self.home.name
        install = self.root / "install.sh"
        preview = self.invoke(install, "--dry-run")
        self.assertIn(str(self.gcc), preview.stdout)
        self.assertIn(str(self.pico), preview.stdout)
        self.assertNotIn(str(self.atfe), preview.stdout)
        self.assertFalse(self.home.exists())
        self.invoke(install, "--offline", "--with-atfe")
        self.invoke(install, "check", "--with-atfe")
        self.assertTrue(os.access(self.atfe / "bin/clang", os.X_OK))
        self.invoke(self.root / "export.sh", success=False)
        for shell in ("bash", "zsh"):
            if not shutil.which(shell):
                continue
            with self.subTest(shell=shell):
                self.invoke(
                    shell,
                    "-c",
                    r"""
                    set -eu
                    start=$PWD
                    export SIFLI_SDK_MANAGED_PATHS=/obsolete
                    export PATH="/obsolete:$PATH"
                    source "$FIXTURE/export.sh"
                    test "$PWD" = "$start"
                    test "$SIFLI_SDK_PATH" = "$FIXTURE"
                    test "$SIFLI_SDK_TOOLS_PATH" = "$start/custom tools"
                    test "$SIFLI_SDK_VERSION" = 1.2.3
                    version=$(python3 -c 'import sys; print("%s.%s" % sys.version_info[:2])')
                    test "$version" = "$(cat "$FIXTURE/.python-version")"
                    test "$(sdk.py)" = "$VIRTUAL_ENV"
                    test "$(sftool --version)" = 'sftool 1.0'
                    case ":$PATH:" in *:/obsolete:*) exit 1 ;; esac
                    case "$PATH" in */next/toolchains/*) exit 1 ;; esac
                    saved=$PATH
                    source "$FIXTURE/export.sh" --help
                    test "$PATH" = "$saved"
                    source "$FIXTURE/export.sh"
                    test "$PATH" = "$saved"
                    test "$SIFLI_SDK_TOOLCHAIN" = gcc
                    source "$FIXTURE/export.sh" -t atfe
                    test "$SIFLI_SDK_TOOLCHAIN" = atfe
                    [[ "$SIFLI_SDK_TOOLS_INSTALL_CMD" == *--with-atfe* ]]
                    test "$PATH" = "$saved"
                    source "$FIXTURE/export.sh" --profile build
                    test "$SIFLI_SDK_TOOLCHAIN" = gcc
                    [[ "$SIFLI_SDK_TOOLS_INSTALL_CMD" != *--with-atfe* ]]
                    test "$SIFLI_SDK_PROFILE" = build
                    test "$PATH" != "$saved"
                    source "$FIXTURE/export.sh" --profile default
                    test "$PATH" = "$saved"
                """,
                )
        self.assertFalse((self.base / "unexpected").exists())

    def test_optional_compiler_requires_explicit_installation(self):
        install = self.root / "install.sh"
        self.invoke(install, "--offline")
        self.invoke(install, "check")
        self.assertFalse(self.atfe.exists())
        check = self.invoke(install, "--check", "--with-atfe", success=False)
        self.assertIn("--with-atfe", check.stderr)
        activate = self.invoke(
            "bash",
            "-c",
            r"""
            source "$FIXTURE/export.sh" || exit 1
            saved=$PATH
            if source "$FIXTURE/export.sh" -t atfe; then exit 1; fi
            test "$saved" = "$PATH" && test "$SIFLI_SDK_TOOLCHAIN" = gcc
            """,
        )
        self.assertIn("--with-atfe", activate.stderr)
        self.assertFalse(self.atfe.exists())

    def test_unsupported_atfe_host_still_supports_gcc(self):
        install = self.root / "install.sh"
        packages = json.loads(self.manifest.read_text())
        packages["tools"]["atfe"]["assets"].clear()
        self.manifest.write_text(json.dumps(packages))
        unsupported = self.invoke(install, "--dry-run", "--with-atfe", success=False)
        self.assertIn("No pinned atfe", unsupported.stderr)
        self.invoke(install, "--dry-run")
        self.assertFalse(self.home.exists())

    def test_checkouts_reuse_unpacked_tools_without_archives(self):
        other = shutil.copytree(self.root, self.base / "second SDK")
        self.invoke(self.root / "install.sh", "--offline", "--profile", "build")
        compiler = self.gcc / "bin/arm-none-eabi-gcc"
        header = self.pico / "include/stdio.h"
        self.assertTrue(os.access(compiler, os.X_OK))
        self.assertFalse((self.pico / "other").exists())
        identity = [file.stat().st_ino for file in (compiler, header)]
        (self.dist / "gcc.tar.xz").unlink()
        (self.dist / "picolibc.zip").unlink()
        self.invoke(other / "install.sh", "--offline")
        self.invoke(other / "install.sh", "--check")
        self.assertEqual(identity, [file.stat().st_ino for file in (compiler, header)])
        self.assertFalse(self.atfe.exists())

    def test_new_gcc_archive_preserves_the_previous_installation(self):
        self.invoke(self.root / "install.sh", "--offline")
        other = shutil.copytree(self.root, self.base / "second SDK")
        archive = self.dist / "gcc.tar.xz"
        replacement = b"#!/bin/sh\necho gcc 1.0 revision 2\n"
        executable_archive(archive, "bin/arm-none-eabi-gcc", replacement)
        pin = sdk.digest(archive)
        lock = json.loads(self.manifest.read_text())
        lock["tools"]["gcc"]["assets"][self.host]["sha256"] = pin
        (other / "tools/tools.json").write_text(json.dumps(lock))
        self.invoke(other / "install.sh", "update", "--offline")
        updated = self.gcc.with_name(f"gcc-1.0-{pin[:12]}")
        self.assertEqual((updated / "bin/arm-none-eabi-gcc").read_bytes(), replacement)
        self.invoke(self.root / "install.sh", "--check")

    def test_wrong_compiler_version_is_never_published(self):
        packages = json.loads(self.manifest.read_text())
        packages["tools"]["atfe"]["version"] = "2.0"
        self.manifest.write_text(json.dumps(packages))
        failed = self.invoke(self.root / "install.sh", "--offline", "--with-atfe", success=False)
        self.assertIn("Unexpected version", failed.stderr)
        self.assertFalse(list(self.atfe.parent.glob("atfe-*")))
        self.invoke(self.root / "install.sh", "check")

    def test_toolchain_damage_and_offline_repair(self):
        install = self.root / "install.sh"
        self.invoke(install, "--offline")
        lib = self.pico / "lib/thumb/v8-m.main/nofp/libm.a"
        lib.write_bytes(b"broken")  # Same size as the original.
        check = self.invoke(install, "--check", success=False)
        self.assertIn("damaged picolibc", check.stderr)
        self.assertEqual(lib.read_bytes(), b"broken")
        self.invoke(install, "update", "--offline")
        self.assertEqual(lib.read_bytes(), b"libm.a")
        compiler = self.gcc / "bin/arm-none-eabi-gcc"
        compiler.unlink()
        (self.dist / "gcc.tar.xz").write_bytes(b"bad archive")
        failed = self.invoke(install, "--offline", success=False)
        self.assertIn("offline artifact", failed.stderr)
        self.assertFalse(compiler.exists())
        self.assertEqual(lib.read_bytes(), b"libm.a")

    def test_integrity_recovery_and_lock_change(self):
        install = self.root / "install.sh"
        self.invoke(install, "--offline", "--profile", "build")
        binary = next(self.home.rglob("bazel"))
        self.assertFalse(list(self.home.rglob("sftool")))
        binary.write_bytes(b"corrupt executable")
        check = self.invoke(install, "--check", "--profile", "build", success=False)
        self.assertIn("damaged bazel", check.stderr)
        self.invoke(install, "update", "--offline")
        self.assertEqual(binary.read_bytes(), self.bazel.read_bytes())
        with (self.root / "uv.lock").open("a") as lock:
            lock.write("\n# lock revision\n")
        result = self.invoke(
            "bash",
            "-c",
            r"""
            saved=$PATH
            if source "$FIXTURE/export.sh"; then exit 1; fi
            test "$saved" = "$PATH" && test -z "$SIFLI_SDK_PATH"
        """,
        )
        self.assertIn("install.sh", result.stderr)
        self.invoke(install, "--offline")
        self.assertEqual(len(list(self.home.rglob("pyvenv.cfg"))), 2)
