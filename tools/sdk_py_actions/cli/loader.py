# SPDX-FileCopyrightText: 2019-2024 Espressif Systems (Shanghai) CO LTD
# SPDX-FileCopyrightText: 2025-2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Load SiFli SDK v2 extensions from the SDK, additional directories and a product."""

import importlib
import importlib.util
import os
import sys
from dataclasses import dataclass, field
from pathlib import Path
from pkgutil import iter_modules

from sdk_py_actions.errors import EnvironmentError as SdkEnvironmentError

from .registry import CommandRegistry

EXTENSION_API_VERSION = 2
BUILTINS = Path(__file__).resolve().parents[1]


@dataclass
class ExtensionLoadReport:
    loaded: list[str] = field(default_factory=list)
    skipped: list[str] = field(default_factory=list)

    def print_summary(self):
        if "_SDK.PY_COMPLETE" not in os.environ:
            for item in self.skipped:
                print(f"WARNING: skipped extension: {item}", file=sys.stderr)


def _extra_paths():
    value = os.environ.get("SIFLI_SDK_EXTRA_ACTIONS_PATH", "")
    parts = value.split(";" if ";" in value else os.pathsep)
    return dict.fromkeys(
        Path(part.strip()).expanduser().resolve() for part in parts if part.strip()
    )


def _modules(directory):
    for module in sorted(iter_modules([str(directory)]), key=lambda item: item.name):
        if module.name.endswith("_ext"):
            yield (
                directory / module.name / "__init__.py"
                if module.ispkg
                else directory / f"{module.name}.py"
            )


def _load_file(path, name):
    # Keep two plugins named demo_ext.py in different directories independent.
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError(f"Cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    try:
        spec.loader.exec_module(module)
    except BaseException:
        sys.modules.pop(name, None)
        raise
    return module


def _register(registry, module, name):
    extension = getattr(module, "extension", None)
    if extension is None:
        extension_id = getattr(module, "EXTENSION_ID", name)
        version = getattr(module, "EXTENSION_API_VERSION", None)
        register = getattr(module, "register", None)
    else:
        extension_id = getattr(extension, "id", name)
        version = getattr(extension, "api_version", None)
        register = getattr(extension, "register", None)

    if version != registry.api_version:
        raise SdkEnvironmentError(
            f'Extension "{extension_id}" API version mismatch: expected {registry.api_version}, got {version}'
        )
    if not callable(register):
        raise SdkEnvironmentError(f'Extension "{extension_id}" does not provide register(registry)')
    register(registry)
    return extension_id


def load_extensions(registry: CommandRegistry, project: Path, strict: bool):
    report = ExtensionLoadReport()
    if not BUILTINS.is_dir():
        raise SdkEnvironmentError(f"Missing built-in extension directory: {BUILTINS}")

    def load(path, origin):
        name = path.parent.name if path.name == "__init__.py" else path.stem
        try:
            if origin == "builtin":
                module = importlib.import_module(f"sdk_py_actions.{name}")
                extension_id = _register(registry, module, name)
            else:
                # Alias conflicts and invalid Click options can surface after register()
                # returns. Validate the whole tree before accepting any of this plugin.
                module_name = (
                    "sdk_ext" if origin == "project" else f"_sdk_{len(report.loaded)}_{name}"
                )
                module = _load_file(path, module_name)
                with registry.transaction():
                    extension_id = _register(registry, module, name)
                    registry.build_click(root_callback=None, root_help="")
            report.loaded.append(f"{extension_id} ({origin})")
        except Exception as exc:
            message = f"{name} ({origin}: {path}): {exc}"
            if origin == "builtin" or strict:
                raise SdkEnvironmentError(f"Failed to load extension {message}") from exc
            report.skipped.append(message)

    for path in _modules(BUILTINS):
        load(path, "builtin")
    for directory in _extra_paths():
        if directory == BUILTINS:
            continue
        if not directory.is_dir():
            message = f"Extension directory does not exist: {directory}"
            if strict:
                raise SdkEnvironmentError(message)
            report.skipped.append(message)
            continue
        # Helpers imported by callbacks use the same search path as registration.
        if str(directory) not in sys.path:
            sys.path.append(str(directory))
        for path in _modules(directory):
            load(path, "external")

    project_plugin = project / "sdk_ext.py"
    if project_plugin.is_file():
        load(project_plugin, "project")
    return report
