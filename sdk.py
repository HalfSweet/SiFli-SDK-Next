#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2019-2024 Espressif Systems (Shanghai) CO LTD
# SPDX-FileCopyrightText: 2025-2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""SiFli SDK Next developer commands."""

import logging
import os
import shlex
import subprocess
import sys
import tomllib
import traceback
from contextlib import chdir
from pathlib import Path

import click

if __name__ == "__main__":
    sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools"))

from sdk_py_actions.cli import (
    SDK_CONTEXT_KEY,
    CommandRegistry,
    CommandRunner,
    SdkConfig,
    SdkContext,
)
from sdk_py_actions.cli.loader import EXTENSION_API_VERSION, load_extensions
from sdk_py_actions.cli.registry import OptionSpec
from sdk_py_actions.errors import FatalError, UsageError

from tools.artifacts import build_directory
from tools.config import ConfigError
from tools.project import BUILD_DIR, discover_project


def expand_file_arguments(argv):
    """Read response files relative to their parent and avoid printing private arguments."""

    def expand(args, parent, stack):
        for arg in args:
            if not arg.startswith("@") or arg.startswith("@@"):
                yield arg[1:] if arg.startswith("@@") else arg
                continue
            path = (parent / arg[1:]).resolve()
            if path in stack:
                raise UsageError(f"Circular response file reference: {path}")
            try:
                tokens = shlex.split(path.read_text(encoding="utf-8"))
            except (OSError, ValueError) as exc:
                raise UsageError(f"Cannot read response file {path}: {exc}") from exc
            yield from expand(tokens, path.parent, stack + (path,))

    return list(expand(map(str, argv), Path.cwd(), ()))


def _version(ctx, param, value):
    if value and not ctx.resilient_parsing:
        version = tomllib.loads((ROOT / "pyproject.toml").read_text())["project"]["version"]
        click.echo(f"SiFli SDK Next {version}")
        ctx.exit()


def _root_options():
    return [
        {
            "names": ["--version"],
            "help": "Show the SDK version.",
            "is_flag": True,
            "expose_value": False,
            "is_eager": True,
            "callback": _version,
        },
        {
            "names": ["-C", "--project-dir"],
            "help": "Run from this directory and look for the enclosing project.",
            "type": click.Path(exists=True, file_okay=False, resolve_path=True, path_type=Path),
            "default": Path.cwd(),
        },
        {
            "names": ["-B", "--build-dir"],
            "help": (
                "Publish or clean firmware here. Relative paths start in the working directory or -C. "
                "Defaults to each project's build/."
            ),
            "type": click.Path(path_type=Path),
        },
        {
            "names": ["-v", "--verbose"],
            "help": "Show loaded extensions and debug messages.",
            "is_flag": True,
        },
        {"names": ["--no-hints"], "help": "Suppress extension hints.", "is_flag": True},
        {
            "names": ["--strict-extensions"],
            "help": "Fail on an external or project extension error.",
            "is_flag": True,
        },
    ]


def init_cli(argv):
    """Discover extensions for the selected project before Click resolves subcommands."""
    args = expand_file_arguments(argv)
    options = _root_options()
    params = [OptionSpec.from_dict(item).to_click_param() for item in options]
    bootstrap = click.Group(params=params)
    with bootstrap.make_context("sdk.py", list(args), resilient_parsing=True) as ctx:
        start = ctx.params.get("project_dir") or Path.cwd()
        project = discover_project(start, extensions=True) or start
        strict = ctx.params.get("strict_extensions")

    registry = CommandRegistry(api_version=EXTENSION_API_VERSION)
    registry.register_root_options(options)
    report = load_extensions(registry, project, strict)

    @click.pass_context
    def root(ctx, project_dir, build_dir, verbose, no_hints, strict_extensions, **extra):
        if project_dir != start:
            raise UsageError("Specify --project-dir before any extension-specific options")
        if ctx.get_parameter_source("project_dir") is click.core.ParameterSource.COMMANDLINE:
            ctx.with_resource(chdir(project_dir))
        if build_dir is not None:
            try:
                build_dir = build_directory(build_dir)
            except ConfigError as exc:
                raise UsageError(str(exc)) from exc
            if build_dir == project:
                raise UsageError("The build directory must differ from the project directory")
        logger = logging.getLogger("sdk")
        if not logger.handlers:
            logger.addHandler(logging.StreamHandler(sys.stderr))
        logger.setLevel(logging.DEBUG if verbose else logging.INFO)
        for item in report.loaded:
            logger.debug("Loaded extension %s", item)

        os.environ.update(PYTHON=sys.executable, BSP_ROOT=str(project), SIFLI_SDK_PATH=str(ROOT))
        if "SIFLI_SDK_PYTHON_ENV_PATH" in os.environ:
            os.environ.setdefault("ENV_ROOT", os.environ["SIFLI_SDK_PYTHON_ENV_PATH"])
        ctx.ensure_object(dict)[SDK_CONTEXT_KEY] = SdkContext(
            project_dir=str(project),
            build_dir=str(build_dir or project / BUILD_DIR),
            env=dict(os.environ),
            logger=logger,
            runner=CommandRunner(logger),
            config=SdkConfig(
                strict_extensions=strict_extensions,
                verbose=verbose,
                no_hints=no_hints,
                group_options={"": extra} if extra else {},
                build_dir_explicit=build_dir is not None,
            ),
        )

    settings = {"max_content_width": 140, "help_option_names": ["-h", "--help"]}
    return registry.build_click(root, __doc__, settings), report, args


def main(argv=None):
    try:
        cli, report, args = init_cli(sys.argv[1:] if argv is None else argv)
        report.print_summary()
        result = cli.main(
            args=args,
            prog_name=os.getenv("SDK_PY_PROGRAM_NAME", "sdk.py"),
            complete_var="_SDK.PY_COMPLETE",
            standalone_mode=False,
        )
        return result if isinstance(result, int) else 0
    except click.ClickException as exc:
        exc.show()
        return exc.exit_code
    except (click.Abort, KeyboardInterrupt):
        return 130
    except subprocess.CalledProcessError as exc:
        return exc.returncode
    except Exception as exc:  # noqa: BLE001 - report third-party failures at the CLI boundary.
        print(f"sdk: {exc}", file=sys.stderr)
        if os.getenv("SDK_PY_DEBUG_EXCEPTIONS") == "1":
            traceback.print_exc()
        if isinstance(exc, FatalError):
            return exc.exit_code
        if isinstance(exc, (ConfigError, OSError, subprocess.TimeoutExpired)):
            return 1
        return 10


if __name__ == "__main__":
    sys.exit(main())
