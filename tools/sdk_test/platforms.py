# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Derive test prerequisites from the same SoC and board declarations as the product."""

import os
import re
from pathlib import Path
from typing import Iterable, List, Optional, Set

from tools.config import ConfigError, Resolver, board_names

from .errors import PlatformError

REPOSITORY_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_TRAILING_DIGITS = re.compile(r"\d+$")


def features_path(platform: str, root: str = REPOSITORY_ROOT) -> str:
    if not re.fullmatch(r"[A-Za-z0-9_-]+", platform):
        raise PlatformError(f"Invalid platform {platform!r}")
    return os.path.join(root, "components", "boards", platform, "board.yaml")


def _profile(platform, root, project=None):
    path = features_path(platform, root)
    try:
        resolver = Resolver(Path(root))
        if project is not None:
            resolver.product_dir = Path(project)
        if platform in board_names(resolver.root, resolver.product_dir):
            return resolver.profile(platform)
        return resolver.profile(part=platform)
    except (ConfigError, OSError) as exc:
        raise PlatformError(f"Cannot load {path}: {exc}") from exc


def jlink_device(platform: str, root: str = REPOSITORY_ROOT) -> Optional[str]:
    if not os.path.isfile(features_path(platform, root)):
        return None
    return _profile(platform, root).get("model")


def type_of(feature: str) -> str:
    """The type an instance belongs to: ``spi1`` -> ``spi``, ``gpio`` -> ``gpio``."""
    return _TRAILING_DIGITS.sub("", feature) or feature


def platform_types(features: Iterable[str]) -> Set[str]:
    """Every type the given instances provide."""
    return {type_of(feature) for feature in features}


def unsatisfied(features: Iterable[str], requirements: Iterable[str]) -> List[str]:
    """The requirements a platform does not meet, in the order they were given.

    A requirement is met by an instance of that name, or by any instance of that
    type. Empty means the platform satisfies everything asked of it.
    """
    available = set(features)
    types = platform_types(available)
    return [name for name in requirements if name not in available and name not in types]


def declared_features(platform: str, root: str = REPOSITORY_ROOT) -> Optional[List[str]]:
    if not os.path.isfile(features_path(platform, root)):
        return None
    return load_platform_features(platform, root)


def load_platform_features(
    platform: str, root: str = REPOSITORY_ROOT, project: Optional[str] = None
) -> List[str]:
    board = _profile(platform, root, project)
    features = set(board["cores"]) | set(board.get("memory", {}))
    for core in board["cores"].values():
        features.update(core.get("capabilities", []))
        features.update(core.get("runtimes", []))
    for group in board.get("fixed", {}).values():
        features.update(name.lower() for name in group.get("peripheral", []) if "." not in name)
    for service in board.get("rom_services", {}).values():
        features.update(service.get("host_capabilities", []))
    return sorted(features)
