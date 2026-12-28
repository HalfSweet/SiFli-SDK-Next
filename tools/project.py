"""Locate, create and verify SDK products, including independent Bzlmod projects."""

import json
import os
import re
import shutil
import tempfile
from dataclasses import dataclass
from pathlib import Path

from ruamel.yaml import YAML

from .artifacts import artifact_files
from .config import ROOT, ConfigError, Resolver, target_choice
from .pack import unpack

TARGET_FILE = ".sdk-target"
BUILD_DIR = "build"


def discover_project(start: Path, *, extensions: bool = False) -> Path | None:
    """Find the closest project without leaving the enclosing Bazel module."""
    for directory in (start, *start.parents):
        if (directory / "product.yaml").is_file():
            return directory
        if extensions and (directory / ".project.toml").is_file():
            return directory
        if (directory / "MODULE.bazel").is_file():
            break
    return None


@dataclass(frozen=True)
class Product:
    workspace: Path
    package: str

    @property
    def source(self):
        return self.workspace / self.package / "product.yaml"

    @property
    def target(self):
        return f"//{self.package}:firmware"

    @property
    def target_file(self) -> Path:
        return self.source.with_name(TARGET_FILE)

    def selected_target(self, override: str | None = None) -> str | None:
        """Snapshot the CLI override once for planning, building and checking artifacts."""
        if override is not None:
            board, part = target_choice(override, project=self.source.parent)
            return board or part

        path = self.target_file
        try:
            if path.is_symlink():
                raise ConfigError("target selection must be local to the product")
            name = path.read_text(encoding="utf-8").removesuffix("\n")
            board, part = target_choice(name, project=self.source.parent)
            return board or part
        except FileNotFoundError:
            return None
        except (UnicodeError, ConfigError) as exc:
            raise ConfigError(f"{path}: {exc}. Use sdk.py set-target --reset") from exc

    def set_target(self, name: str) -> str:
        """Validate the full plan before atomically replacing the local selection."""
        selected = name.lower()
        Resolver().resolve(self.source, target=selected)
        with tempfile.TemporaryDirectory(dir=self.source.parent) as tmp:
            scratch = Path(tmp) / TARGET_FILE
            scratch.write_text(selected + "\n", encoding="utf-8")
            scratch.replace(self.target_file)
        return selected

    @classmethod
    def locate(cls, name: str):
        folder = Path(name).resolve()
        project = cls(folder, "")
        if (folder / "MODULE.bazel").is_file() and project.source.is_file():
            return project
        if folder.parent == ROOT / "examples":
            name = folder.name
        if name in example_names():
            return cls(ROOT, f"examples/{name}")
        raise ConfigError(f"{name}: expected an SDK example name or Bazel product directory")


def built_product(
    product: Path,
    folder: Path,
    *,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    """Check the exact bytes to execute before starting a simulator or opening a port."""
    try:
        manifest = json.loads((folder / "firmware.manifest.json").read_bytes())
        plan, payloads = unpack(
            (folder / "firmware.plan.json").read_bytes(),
            manifest,
            (folder / "firmware.bin").read_bytes(),
        )
    except (ValueError, KeyError, TypeError) as exc:
        raise ConfigError(f"{product}: invalid firmware bundle: {exc}") from exc
    if plan != Resolver().resolve(product, preset=preset, target=target, mode=mode).plan:
        raise ConfigError(f"{product}: Bazel and CLI plans differ")
    return plan, payloads, manifest


def example_names() -> tuple[str, ...]:
    """Discover the products that can be built in place or used to start a project."""
    return tuple(
        folder.name
        for folder in sorted(ROOT.glob("examples/*"))
        if folder.name != ".sdk"
        and (folder / "product.yaml").is_file()
        and (folder / "BUILD.bazel").is_file()
        and not (folder / "MODULE.bazel").exists()
    )


def _module(example: str, project: Path) -> str:
    python_version = (ROOT / ".python-version").read_text().strip()
    try:
        sdk = Path(os.path.relpath(ROOT, project)).as_posix()
    except ValueError:  # Windows paths on different drives have no relative form.
        sdk = ROOT.as_posix()
    return f'''module(name = "{example}_app")

bazel_dep(name = "sifli_sdk", version = "0.1.0")
bazel_dep(name = "rules_cc", version = "0.2.25")
bazel_dep(name = "rules_python", version = "1.7.0")
local_path_override(module_name = "sifli_sdk", path = {json.dumps(sdk, ensure_ascii=False)})

python = use_extension("@rules_python//python/extensions:python.bzl", "python")
python.toolchain(python_version = {json.dumps(python_version)})

configure = use_repo_rule("@sifli_sdk//bazel:plan.bzl", "configure_product")
configure(
    name = "{example}_plan",
    product = "//:product.yaml",
)
'''


def _local_main(project: Path):
    """Materialize a shared application entry, leaving SDK libraries as dependencies."""
    if any((project / name).is_file() for name in ("main.c", "main.cc")):
        return
    build = project / "BUILD.bazel"
    text = build.read_text(encoding="utf-8")
    # Only the explicit main source is copied. All other labels, including the
    # plan repository and SDK dependencies, work in both Bzlmod workspaces.
    shared = re.search(r"""\bmain\s*=\s*["'](@sifli_sdk//([\w-]+(?:/[\w-]+)*):main\.c)["']""", text)
    if not shared:
        raise ConfigError("expected main.c, main.cc or a shared @sifli_sdk//package:main.c source")
    shutil.copyfile(ROOT / shared[2] / "main.c", project / "main.c")
    build.write_text(text.replace(shared[1], "main.c"), encoding="utf-8")


def _copy_template(source: Path, out: Path):
    exclude = shutil.ignore_patterns(
        ".sdk",
        "bazel-*",
        "__pycache__",
        "*.py[cod]",
        ".pytest_cache",
        ".ruff_cache",
        ".DS_Store",
        ".git",
        ".venv",
        "test-out",
        "runner.local.yaml",
        "binding.local.yaml",
        TARGET_FILE,
    )
    outputs = {source / BUILD_DIR}

    def ignore(directory, names):
        folder = Path(directory)
        # A custom -B directory can also contain source files belonging to the example.
        if "firmware.plan.json" in names and (
            "flash.json" in names or "firmware.manifest.json" in names
        ):
            outputs.update(folder / name for name in artifact_files(folder / "firmware.plan.json"))
        return exclude(directory, names) | {name for name in names if folder / name in outputs}

    shutil.copytree(source, out, ignore=ignore)


def create_project(path: Path, example: str | None = None, *, part: str | None = None):
    """Copy an example or start a board-independent SRAM application."""
    if part is not None and example is not None:
        raise ConfigError("--example and --part are mutually exclusive")
    if example is None:
        example = "minimal" if part is not None else "freertos"
    if example not in example_names():
        raise ConfigError(f"unknown SDK example: {example}")
    source = ROOT / "examples" / example
    path = path.absolute()
    if path.exists() or path.is_symlink():
        raise ConfigError(f"{path}: destination already exists")
    if path.resolve().is_relative_to(source.resolve()):
        raise ConfigError(f"{path}: destination is inside the source example")
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as directory:
        out = Path(directory) / "project"
        _copy_template(source, out)
        if part is not None:
            product = out / "product.yaml"
            # Preserve hexadecimal memory ranges and comments from the SDK template.
            yaml = YAML()
            data = yaml.load(product)
            data["part"] = part.lower()
            yaml.dump(data, product)
            Resolver().resolve(product)
        _local_main(out)
        for filename in (".bazelversion", ".bazelrc", ".bazelignore", ".python-version"):
            shutil.copyfile(ROOT / filename, out / filename)
        module = _module(example, path.resolve())
        if (out / "deps.MODULE.bazel").is_file():
            module += '\ninclude("//:deps.MODULE.bazel")\n'
        (out / "MODULE.bazel").write_text(module, encoding="utf-8")
        (out / ".gitignore").write_text(
            f"/.sdk/\n/bazel-*\n/{BUILD_DIR}/\n/test-out/\n/{TARGET_FILE}\n"
            "__pycache__/\n.pytest_cache/\n",
            encoding="utf-8",
        )
        out.rename(path)
    print(f"Created {path} from {example}\nBuild inside the new project with sdk.py build")
