"""Publish and clean only the files belonging to a firmware plan."""

import json
import shutil
import sys
import tempfile
from pathlib import Path

from .config import SCHEMA, ConfigError, validate

_PLAN = "firmware.plan.json"
_TABLE = "generated/ptab.yaml"


def artifact_files(path: Path) -> set[str]:
    """Mirror DefaultInfo in bazel/product.bzl and components/nor/defs.bzl."""
    try:
        plan = json.loads(path.read_bytes())
    except ValueError as exc:
        raise ConfigError(f"{path}: invalid firmware plan: {exc}") from exc
    if (
        not isinstance(plan, dict)
        or plan.get("format") != 1
        or not isinstance(plan.get("images"), dict)
        or not plan["images"]
        or ("ptab" in plan) == ("bundle_size" in plan)
    ):
        raise ConfigError(f"{path}: invalid firmware plan")
    if "ptab" in plan:
        files = {_PLAN, _TABLE, "ftab.bin", "flash.json"}
        if "otadata" in plan["ptab"].get("bindings", {}):
            files.add("otadata.bin")
    else:
        files = {_PLAN, "firmware.bin", "firmware.manifest.json"}
    for image in plan["images"]:
        # The previous plan in a user-selected directory also drives stale file removal.
        validate(image, SCHEMA["$defs"]["id"], str(path))
        files.update((f"{image}.bin", f"firmware_{image}.elf"))
    return files


def build_directory(path: Path) -> Path:
    """Check each component before resolving aliases such as -B link/subdirectory."""
    path = path.absolute()
    directory = Path(path.anchor)
    for name in path.parts[1:]:
        if name == "..":
            directory = directory.parent
            continue
        directory /= name
        if name.casefold() in {".sdk", "bazel-bin", "bazel-out", "bazel-testlogs"}:
            raise ConfigError(f"{path}: choose a directory outside Bazel outputs and .sdk")
        # macOS exposes its system temporary directories through these aliases.
        if sys.platform == "darwin" and directory in (Path("/tmp"), Path("/var")):
            directory = directory.resolve()
            continue
        if directory.is_symlink() or directory.is_junction():
            raise ConfigError(f"{directory}: the build directory cannot follow a symlink")
        if directory.exists() and not directory.is_dir():
            raise ConfigError(f"{directory}: expected a build directory")
    return directory


def _published_files(destination: Path, current: set[str]) -> set[str]:
    """Validate the complete set of paths before making any change."""
    plan = destination / _PLAN
    if plan.is_symlink() or (plan.exists() and not plan.is_file()):
        raise ConfigError(f"{plan}: expected a regular file")
    previous = artifact_files(plan) if plan.is_file() else set()
    for name in current | previous:
        path = destination / name
        if path.parent.is_symlink() or path.parent.is_junction() or path.is_symlink():
            raise ConfigError(f"{path}: refusing to follow a symlink")
        if path.parent.exists() and not path.parent.is_dir():
            raise ConfigError(f"{path.parent}: expected a directory")
        if path.exists() and (name not in previous or not path.is_file()):
            raise ConfigError(f"{path}: refusing to replace an unrelated file or directory")
    return previous


def clean_artifacts(destination: Path) -> int:
    """Remove regular files from one publication, keeping the plan until the end."""
    destination = build_directory(destination)
    previous = _published_files(destination, set())
    removed = 0
    for name in sorted(previous, key=lambda name: name == _PLAN):
        try:
            (destination / name).unlink()
        except FileNotFoundError:
            continue
        removed += 1
    return removed


def publish_artifacts(source: Path, destination: Path) -> None:
    """Stage a complete build, then replace only files owned by the previous plan."""
    source, destination = source.resolve(), build_directory(destination)
    if source.is_relative_to(destination) or destination.is_relative_to(source):
        raise ConfigError(f"{destination}: build directory overlaps Bazel outputs at {source}")

    current = artifact_files(source / _PLAN)
    previous = _published_files(destination, current)

    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination) as tmp:
        staged = Path(tmp)
        for name in current:
            (staged / name).parent.mkdir(exist_ok=True)
            # Bazel's ELF outputs are symlinks to per-image configurations.
            shutil.copyfile(source / name, staged / name)
        for name in current - {_PLAN}:
            (destination / name).parent.mkdir(exist_ok=True)
            (staged / name).replace(destination / name)
        for name in previous - current:
            (destination / name).unlink(missing_ok=True)
        (staged / _PLAN).replace(destination / _PLAN)
