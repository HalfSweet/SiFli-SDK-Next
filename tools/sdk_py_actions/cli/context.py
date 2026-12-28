# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

import logging
from dataclasses import dataclass, field
from typing import Any

from .runner import CommandRunner


@dataclass
class SdkConfig:
    strict_extensions: bool = False
    verbose: bool = False
    no_hints: bool = False
    group_options: dict[str, dict[str, Any]] = field(default_factory=dict)
    build_dir_explicit: bool = False


@dataclass
class SdkContext:
    project_dir: str
    build_dir: str
    env: dict[str, str]
    logger: logging.Logger
    runner: CommandRunner
    config: SdkConfig
