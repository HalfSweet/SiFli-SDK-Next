"""Edit the selected preset's image overrides, or the product when no preset is active."""

import json
import os
import tempfile
from copy import deepcopy
from pathlib import Path

from ruamel.yaml import YAML

from .config import ConfigError, Resolver, preset_path, read_yaml


def _set(doc, key, value):
    image, tail = key.split(".", 1)
    target = doc.setdefault("images", {}).setdefault(image, {})
    if tail == "runtime":
        target["runtime"] = value
    else:
        component, instance, field = tail.split(".")
        instances = target.setdefault("components", {}).setdefault(component, {})
        instances.setdefault(instance, {})[field] = value


def _save(path, originals, edits, expected):
    yaml = YAML()
    yaml.preserve_quotes = True
    yaml.width = 120
    doc = yaml.load(originals[path])
    for key, value in edits.items():
        _set(doc, key, value)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        scratch = Path(tmp.name)
    try:
        yaml.dump(doc, scratch)
        if read_yaml(scratch) != expected:
            raise ConfigError("menu: the YAML round trip changed unrelated values")
        for source, original in originals.items():
            if not source.is_file() or source.read_bytes() != original:
                raise ConfigError(f"{source} changed while editing, refusing to overwrite")
        scratch.chmod(path.stat().st_mode)
        os.replace(scratch, path)
    finally:
        scratch.unlink(missing_ok=True)


def menu(
    path: Path,
    changes: list[str],
    interactive: bool,
    save: bool,
    *,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    originals = {path: path.read_bytes()}
    product = read_yaml(path)
    if preset is None and isinstance(product, dict):
        preset = product.get("preset")
    destination = path
    layer = product
    if preset is not None:
        destination = preset_path(path, preset)
        originals[destination] = destination.read_bytes()
        layer = read_yaml(destination)

    def resolve(candidate):
        if preset is None:
            return Resolver().resolve(path, candidate, target=target, mode=mode)
        return Resolver().resolve(
            path, product, preset=preset, preset_data=candidate, target=target, mode=mode
        )

    current = resolve(layer)
    edits = {}

    def apply(change):
        nonlocal current, layer
        key, sep, text = change.partition("=")
        key = key.strip()
        if not sep or key not in current.menu:
            raise ConfigError(f"expected a visible path=value, got {change!r}")
        try:
            value = json.loads(text)
        except json.JSONDecodeError:
            value = text.strip()
        items = value if isinstance(value, list) else [value]
        if any(type(item) not in (bool, int, str) for item in items):
            raise ConfigError(f"{key}: expected integers, booleans or strings")
        trial = deepcopy(layer)
        _set(trial, key, value)
        current = resolve(trial)
        layer = trial
        edits[key] = value

    for change in changes:
        apply(change)
    while True:
        for key, item in current.menu.items():
            value = json.dumps(item["value"], ensure_ascii=False)
            print(f"{key}={value}  [{item['source']}]  {item['title']}")
        if not interactive:
            break
        try:
            command = input("path=value / save / quit > ").strip()
        except (EOFError, KeyboardInterrupt):
            return
        if command in ("save", "quit"):
            save = command == "save"
            break
        try:
            apply(command)
        except ConfigError as exc:
            print(f"error: {exc}")
    if edits and save:
        _save(destination, originals, edits, layer)
        print(f"Saved {destination}")
    elif edits:
        print("Preview only. No files changed.")
