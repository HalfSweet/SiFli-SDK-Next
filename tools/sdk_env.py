"""Install the locked host environment and describe it to the calling shell.

Only uv and the standard library are needed here. Bazel links the installed
compiler and sysroot into each workspace and resolves the application dependencies.
"""

import argparse
import hashlib
import http.client
import json
import os
import platform
import shlex
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import tomllib
import urllib.parse
import urllib.request
import zipfile
from contextlib import redirect_stdout
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "tools/tools.json").read_bytes())
PYTHON = (ROOT / ".python-version").read_text().strip()
BAZEL = (ROOT / ".bazelversion").read_text().strip()
WINDOWS = os.name == "nt"


class SetupError(Exception):
    pass


def enabled(key):
    return os.getenv(key, "").strip().lower() in {"1", "true", "yes", "on"}


def host_key():
    machine = platform.machine().lower()
    arch = {"amd64": "x86_64", "aarch64": "arm64"}.get(machine, machine)
    return f"{platform.system().lower()}-{arch}"


def executable_name(name, host):
    return name + ".exe" if host.startswith("windows-") else name


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def python_environment(home, host):
    # Equivalent checkouts can share a venv. Changing the Python lock creates
    # a new one without invalidating an already active checkout.
    key = hashlib.sha256()
    for filename in (".python-version", "pyproject.toml", "uv.lock"):
        key.update((ROOT / filename).read_bytes() + b"\0")
    return home / "next/envs" / host / key.hexdigest()[:20]


@dataclass(frozen=True)
class Archive:
    name: str
    version: str
    source_url: str
    sha256: str

    @property
    def filename(self):
        return Path(urllib.parse.urlsplit(self.source_url).path).name

    def url(self, mirror):
        if not mirror:
            return self.source_url
        # The GitHub mirror also carries the binaries published on releases.bazel.build.
        if self.name == "bazel":
            path = f"bazelbuild/bazel/releases/download/{self.version}/{self.filename}"
        elif self.source_url.startswith("https://github.com/"):
            path = self.source_url.removeprefix("https://github.com/")
        else:
            return self.source_url
        return f"{mirror.rstrip('/')}/{path}"


@dataclass(frozen=True)
class Tool(Archive):
    executable_sha256: str

    def executable(self, home, host):
        return (
            home
            / "next/tools"
            / host
            / f"{self.name}-{self.version}-{self.sha256[:12]}"
            / executable_name(self.name, host)
        )


@dataclass(frozen=True)
class Toolchain(Archive):
    platform: str
    strip_prefix: str

    def directory(self, home):
        return (
            home
            / "next/toolchains"
            / self.platform
            / f"{self.name}-{self.version}-{self.sha256[:12]}"
        )

    def compiler(self, root):
        driver = "arm-none-eabi-gcc" if self.name == "gcc" else "clang"
        return root / "bin" / executable_name(driver, self.platform)

    def validate(self, root):
        if self.name == "picolibc":
            files = [root / "include/stdio.h"] + [
                root / "lib/thumb" / abi / lib
                for abi in ("v8-m.main+fp/hard", "v8-m.main/nofp")
                for lib in ("libc.a", "libm.a")
            ]
            return all(path.is_file() for path in files)
        compiler = self.compiler(root)
        return compiler.is_file() and os.access(compiler, os.X_OK)


def resolve_tool(name, host):
    """Resolve one download independently of the profile that requested it."""
    if name not in LOCK["tools"]:
        raise SetupError(f"Unknown tool {name!r} in tools/tools.json")
    spec = LOCK["tools"][name]
    try:
        version = BAZEL if name == "bazel" else spec["version"]
        assets = spec["assets"]
        key = host if host in assets else "any"
        if key not in assets:
            raise SetupError(f"No pinned {name} for {host}")
        asset = assets[key]
        url = asset["url"].replace("{version}", version)
        sha256 = asset["sha256"]
        if spec["kind"] == "executable":
            return Tool(name, version, url, sha256, asset.get("executable_sha256", sha256))
        if spec["kind"] == "toolchain":
            prefix = asset.get("strip_prefix", "").replace("{version}", version)
            return Toolchain(name, version, url, sha256, key, prefix)
        raise SetupError(f"Unknown tool kind for {name}: {spec['kind']!r}")
    except KeyError as exc:
        raise SetupError(f"Missing {exc} for {name} in tools/tools.json") from exc


def profile_tools(host, profile, with_atfe=False):
    """Use the same selection for installation, offline checks and shell activation."""
    if profile not in LOCK["profiles"]:
        raise SetupError(f"Unknown profile {profile!r}")
    names = LOCK["profiles"][profile]
    if not isinstance(names, list) or not all(isinstance(name, str) for name in names):
        raise SetupError(f"Expected a list of tool names in profile {profile!r}")
    if len(set(names)) != len(names):
        raise SetupError(f"Duplicate tool in profile {profile!r}")
    if with_atfe and "atfe" not in names:
        names = [*names, "atfe"]
    return [resolve_tool(name, host) for name in names]


def cached_file(tool, cache, offline, mirror):
    path = cache / "dist" / tool.filename
    if path.is_file() and digest(path) == tool.sha256:
        return path
    if offline:
        raise SetupError(f"Missing or corrupt offline artifact {path} (SHA-256 {tool.sha256})")
    path.parent.mkdir(parents=True, exist_ok=True)
    url = tool.url(mirror)
    print(f"Downloading {tool.filename}", file=sys.stderr)
    with tempfile.TemporaryDirectory(dir=path.parent) as staging:
        tmp = Path(staging) / tool.filename
        with urllib.request.urlopen(url, timeout=60) as src, tmp.open("wb") as dst:
            shutil.copyfileobj(src, dst)
        if digest(tmp) != tool.sha256:
            raise SetupError(f"SHA-256 mismatch for {tool.filename}")
        tmp.replace(path)
    return path


def unpack(archive, dest):
    # Copy a single expected file. Never extract archive paths or symlinks.
    if archive.name.endswith(".tar.xz"):
        with tarfile.open(archive, "r:xz") as bundle:
            (member,) = [m for m in bundle if m.isfile() and Path(m.name).name == dest.name]
            with bundle.extractfile(member) as src, dest.open("wb") as dst:
                shutil.copyfileobj(src, dst)
    elif archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as bundle:
            (member,) = [
                m
                for m in bundle.infolist()
                if not m.is_dir() and Path(m.filename).name == dest.name
            ]
            with bundle.open(member) as src, dest.open("wb") as dst:
                shutil.copyfileobj(src, dst)
    else:
        shutil.copyfile(archive, dest)
    dest.chmod(0o755)


def installed(tool, exe):
    return exe.is_file() and os.access(exe, os.X_OK) and digest(exe) == tool.executable_sha256


def install_tool(tool, exe, cache, offline, mirror):
    archive = cached_file(tool, cache, offline, mirror)
    exe.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=exe.parent) as staging:
        binary = Path(staging) / exe.name
        unpack(archive, binary)
        if not installed(tool, binary):
            raise SetupError(f"Invalid executable in {archive.name}")
        version = subprocess.check_output([binary, "--version"], text=True, timeout=20).strip()
        if version != f"{tool.name} {tool.version}":
            raise SetupError(f"Unexpected version in {archive.name}: {version}")
        binary.replace(exe)


def unpack_tree(archive, staging, prefix):
    """Extract into a private directory. A failed install never publishes a partial tree."""
    dest = staging / "unpacked"
    if archive.suffix == ".dmg":
        volume = staging / "volume"
        subprocess.run(
            [
                "/usr/bin/hdiutil",
                "attach",
                "-quiet",
                "-readonly",
                "-nobrowse",
                "-mountpoint",
                volume,
                archive,
            ],
            check=True,
        )
        try:
            subprocess.run(["/usr/bin/ditto", volume / prefix, dest], check=True)
        finally:
            subprocess.run(["/usr/bin/hdiutil", "detach", "-quiet", volume], check=True)
        return dest
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as bundle:
            bundle.extractall(dest)
    else:
        with tarfile.open(archive) as bundle:
            bundle.extractall(dest, filter="data")
    root = dest / prefix
    if not root.is_dir() or root.is_symlink() or not root.resolve().is_relative_to(dest.resolve()):
        raise SetupError(f"Invalid toolchain root {prefix!r} in {archive.name}")
    return root


def tree_digest(root):
    """Cover file names, contents, executable bits and symlink targets."""
    result = hashlib.sha256()
    marker = root / ".sifli.json"
    for path in sorted(root.rglob("*")):
        if path == marker:
            continue
        mode = path.lstat().st_mode
        if stat.S_ISLNK(mode):
            value = "link:" + os.readlink(path)
        elif stat.S_ISREG(mode):
            value = ("exec:" if mode & stat.S_IXUSR else "") + digest(path)
        else:
            continue
        result.update(os.fsencode(path.relative_to(root)) + b"\0" + os.fsencode(value) + b"\0")
    return result.hexdigest()


def toolchain_installed(package, root, *, full):
    try:
        marker = json.loads((root / ".sifli.json").read_bytes())
        return (
            isinstance(marker, dict)
            and marker.get("sha256") == package.sha256
            and isinstance(marker.get("tree"), str)
            and package.validate(root)
            and (not full or marker["tree"] == tree_digest(root))
        )
    except (OSError, ValueError):
        return False


def install_toolchain(package, root, cache, offline, mirror):
    archive = cached_file(package, cache, offline, mirror)
    root.parent.mkdir(parents=True, exist_ok=True)
    print(f"Installing {package.name} {package.version}", flush=True)
    with tempfile.TemporaryDirectory(dir=root.parent) as tmp:
        staging = Path(tmp)
        source = unpack_tree(archive, staging, package.strip_prefix)
        if not package.validate(source):
            raise SetupError(f"Invalid {package.name} layout in {archive.name}")
        if package.name != "picolibc":
            version = subprocess.check_output(
                [package.compiler(source), "--version"], text=True, timeout=30
            )
            if package.version not in version.split():
                raise SetupError(f"Unexpected version in {archive.name}: {version}")
        marker = {"sha256": package.sha256, "tree": tree_digest(source)}
        (source / ".sifli.json").write_text(json.dumps(marker), encoding="utf-8")
        # A concurrent installer may have published a verified tree while we unpacked.
        previous = staging / "previous"
        if root.exists():
            if toolchain_installed(package, root, full=True):
                return
            root.rename(previous)
        try:
            source.rename(root)
        except OSError:
            if not root.exists() and previous.exists():
                previous.rename(root)
            if not toolchain_installed(package, root, full=True):
                raise


def sync_python(venv, *, check, offline, index):
    env = dict(os.environ, UV_PROJECT_ENVIRONMENT=str(venv))
    env.pop("VIRTUAL_ENV", None)
    if check or offline:
        env["UV_OFFLINE"] = "1"
        env["UV_PYTHON_DOWNLOADS"] = "never"

    def uv(*args, **kwargs):
        return subprocess.run(["uv", "--no-config", *args], cwd=ROOT, env=env, check=True, **kwargs)

    if index and not check:
        # Changing the registry of uv sync would invalidate uv.lock. Export
        # the exact versions and hashes and let uv resolve only the file URLs.
        locked = uv("export", "--locked", "--no-emit-project", stdout=subprocess.PIPE).stdout
        if not (venv / "pyvenv.cfg").is_file():
            uv("venv", "--python", PYTHON, str(venv))
        uv(
            "pip",
            "sync",
            "--python",
            str(venv),
            "--require-hashes",
            "--default-index",
            index,
            "-",
            input=locked,
        )
    else:
        uv("sync", "--locked", "--python", PYTHON, *(["--check", "--quiet"] if check else []))


def python_executable(venv):
    return venv / ("Scripts/python.exe" if WINDOWS else "bin/python")


def shell_settings(venv, executables, profile, shell, toolchain):
    pybin = python_executable(venv).parent
    managed = [pybin, *(exe.parent for exe in executables), ROOT]
    if any(os.pathsep in str(folder) for folder in managed):
        raise SetupError(f"SDK and tool paths cannot contain the PATH separator {os.pathsep!r}")
    paths = [str(folder) for folder in managed]
    previous = os.getenv("SIFLI_SDK_MANAGED_PATHS", "").split(os.pathsep)
    remove = {os.path.normcase(os.path.normpath(p)) for p in paths + previous if p}
    rest = [
        p
        for p in os.get_exec_path()
        if not p or os.path.normcase(os.path.normpath(p)) not in remove
    ]
    ps = shell == "powershell"
    ext = "ps1" if ps else "sh"
    version = tomllib.loads((ROOT / "pyproject.toml").read_text(encoding="utf-8"))["project"][
        "version"
    ]

    def command(name):
        script = str(ROOT / f"{name}.{ext}")
        quoted = "'" + script.replace("'", "''") + "'" if ps else shlex.quote(script)
        extra = " --with-atfe" if name == "install" and toolchain == "atfe" else ""
        return f"{quoted} --profile {profile}{extra}"

    revision = ""
    if (ROOT / ".git").exists() and shutil.which("git"):
        revision = subprocess.run(
            ["git", "-C", str(ROOT), "rev-parse", "--verify", "HEAD"],
            capture_output=True,
            check=False,
            text=True,
        ).stdout.strip()
    env = {
        "SIFLI_SDK_GIT_HEAD": revision,
        "SIFLI_SDK_PATH": str(ROOT),
        "SIFLI_SDK": str(ROOT),
        "SIFLI_SDK_VERSION": version,
        "SIFLI_SDK_PROFILE": profile,
        "SIFLI_SDK_TOOLCHAIN": toolchain,
        "SIFLI_SDK_PYTHON_ENV_PATH": str(venv),
        "SIFLI_SDK_PYTHON": str(python_executable(venv)),
        "SIFLI_SDK_MANAGED_PATHS": os.pathsep.join(paths),
        "SIFLI_SDK_TOOLS_INSTALL_CMD": ("& " if ps else "") + command("install"),
        "SIFLI_SDK_TOOLS_EXPORT_CMD": ". " + command("export") + " -t " + toolchain,
        "VIRTUAL_ENV": str(venv),
        "PATH": os.pathsep.join(paths + rest),
    }
    if any("\n" in value or "\r" in value for value in env.values()):
        raise SetupError("SDK environment paths must fit on a single line")
    return env


def prepare_schema(*, offline):
    """Initialize only the SDK's pinned data submodule. Never reset a populated checkout."""
    path = "components/silicon_schema/upstream"
    data = ROOT / path
    marker = data / "common/schema/chip-series.schema.json"
    command = ["git", "submodule", "update", "--init", "--", path]
    if (
        not marker.is_file()
        and not offline
        and (ROOT / ".git").exists()
        and not (data / ".git").exists()
    ):
        subprocess.run(command, cwd=ROOT, check=True)
    if not marker.is_file():
        raise SetupError(
            f"Missing SiliconSchema. Run {' '.join(command)} or supply a complete source tree."
        )
    if (ROOT / ".git").exists() and (data / ".git").exists() and shutil.which("git"):
        expected = subprocess.check_output(["git", "rev-parse", ":" + path], cwd=ROOT)
        actual = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=data)
        if actual != expected:
            raise SetupError(
                f"SiliconSchema revision differs from the SDK. Review local work and run {' '.join(command)}."
            )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    install = commands.add_parser(
        "install", help="Prepare SDK host tools, Python and firmware toolchains"
    )
    install.add_argument("action", nargs="?", choices=["update", "check"])
    install.add_argument("--check", action="store_true", help="verify the installation offline")
    install.add_argument("--dry-run", action="store_true", help="show the selected tools and paths")
    install.add_argument(
        "--with-atfe", action="store_true", help="include Arm Toolchain for Embedded alongside GCC"
    )
    install.add_argument("--cache-dir", type=Path)
    install.add_argument("--mirror", help="base URL mirroring GitHub assets")
    export = commands.add_parser("export", help="Activate a previously installed environment")
    export.add_argument(
        "-t",
        "--toolchain",
        choices=["gcc", "atfe"],
        default="gcc",
        help="default firmware compiler for sdk.py builds",
    )
    for command in (install, export):
        command.add_argument(
            "--shell", choices=["sh", "powershell"], default="sh", help=argparse.SUPPRESS
        )
        command.add_argument("--profile", default="default", choices=LOCK["profiles"])
        command.add_argument("--offline", action="store_true")
    # stdout from export is a machine-readable channel for the shell.
    with redirect_stdout(sys.stderr):
        args = parser.parse_args()
    check = args.command == "export" or args.check or args.action == "check"
    home = Path(os.getenv("SIFLI_SDK_TOOLS_PATH") or "~/.sifli").expanduser().resolve()
    host = host_key()
    venv = python_environment(home, host)
    with_atfe = args.toolchain == "atfe" if args.command == "export" else args.with_atfe
    plan = {
        tool: tool.executable(home, host) if isinstance(tool, Tool) else tool.directory(home)
        for tool in profile_tools(host, args.profile, with_atfe)
    }
    offline = check or args.offline or enabled("SIFLI_SDK_OFFLINE") or enabled("UV_OFFLINE")
    if check or not args.dry_run:
        prepare_schema(offline=offline)
    if not check:
        cache = (
            (args.cache_dir or Path(os.getenv("SIFLI_SDK_CACHE_PATH") or home / "cache"))
            .expanduser()
            .resolve()
        )
        mirror = (
            args.mirror or os.getenv("SIFLI_SDK_GITHUB_ASSETS") or os.getenv("SIFLI_SDK_MIRROR")
        )
        index = os.getenv("SIFLI_SDK_PYPI_DEFAULT_INDEX")
        if enabled("SIFLI_SDK_MIRROR_CHINA"):
            mirror = mirror or "https://downloads.sifli.com/github_assets"
            index = index or "https://mirrors.ustc.edu.cn/pypi/simple"
        print(f"Python {PYTHON}  {venv}", flush=True)
        for tool, path in plan.items():
            print(f"{tool.name} {tool.version}  {path}", flush=True)
        if args.dry_run:
            return
        sync_python(venv, check=False, offline=offline, index=index)
    installer = r".\install.ps1" if args.shell == "powershell" else "./install.sh"
    hint = f"Run {installer} --profile {args.profile}"
    if with_atfe:
        hint += " --with-atfe"
    executables = []
    for tool, path in plan.items():
        if isinstance(tool, Tool):
            executables.append(path)
            if installed(tool, path):
                continue
            install_missing = install_tool
        else:
            if toolchain_installed(tool, path, full=args.command == "install"):
                continue
            install_missing = install_toolchain
        if check:
            raise SetupError(f"Missing or damaged {tool.name} {tool.version}. {hint}")
        install_missing(tool, path, cache, offline, mirror)
    if not (venv / "pyvenv.cfg").is_file() or not os.access(python_executable(venv), os.X_OK):
        raise SetupError(f"Missing Python environment for this checkout. {hint}")
    try:
        sync_python(venv, check=True, offline=True, index=None)
    except subprocess.CalledProcessError as exc:
        raise SetupError(f"Python dependency check failed. {hint}") from exc
    if args.command == "export":
        env = shell_settings(venv, executables, args.profile, args.shell, args.toolchain)
        env["SIFLI_SDK_TOOLS_PATH"] = str(home)
        if args.shell == "powershell":
            print(json.dumps(env))
        else:
            for name, value in env.items():
                print(f"{name}={value}")
    else:
        activate = r". .\export.ps1" if args.shell == "powershell" else "source ./export.sh"
        print(f"SiFli SDK Next ({args.profile}) is ready. Run {activate} --profile {args.profile}")


if __name__ == "__main__":
    try:
        main()
    except (
        SetupError,
        OSError,
        http.client.HTTPException,
        subprocess.SubprocessError,
        ValueError,
        tarfile.TarError,
        zipfile.BadZipFile,
    ) as error:
        sys.exit(f"SiFli SDK setup failed: {error}")
