"""Strict, shared YAML input for user configuration and ptab v3."""

from pathlib import Path

from ruamel.yaml import YAML, YAMLError

from .resources import ConfigError


def read_yaml(path: Path) -> dict:
    """Accept only the JSON-compatible tree used by the SDK, with unique keys."""
    try:
        doc = YAML(typ="safe", pure=True).load(path.read_text(encoding="utf-8"))
    except (YAMLError, OSError, UnicodeError) as exc:
        raise ConfigError(f"{path}: {exc}") from exc

    def check(value, seen):
        if type(value) in (dict, list):
            if id(value) in seen:
                raise ConfigError(f"{path}: shared or recursive YAML containers are unsupported")
            seen.add(id(value))
            if isinstance(value, dict):
                if not all(isinstance(key, str) for key in value):
                    raise ConfigError(f"{path}: mapping keys must be strings")
                value = value.values()
            for item in value:
                check(item, seen)
        elif type(value) not in (int, bool, str, type(None)):
            raise ConfigError(f"{path}: unsupported value {value!r}")

    check(doc, set())
    return doc
