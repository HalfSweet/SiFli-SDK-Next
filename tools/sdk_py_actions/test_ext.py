"""Discover and run test suites against Bazel products and the Lab Agent."""

import sys
from functools import partial

import click
from sdk_test import cli, products
from sdk_test.backends import backend_names
from sdk_test.errors import SdkTestError
from sdk_test.runner import RunOptions

from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.errors import UsageError
from sdk_py_actions.options import AS_JSON, COMPILER
from tools.config import ROOT

EXTENSION_ID = "test"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None


def register(registry: CommandRegistry):
    suite = [
        {"names": ["-T", "--testsuite-root"], "default": str(ROOT / "examples")},
        {"names": ["-t", "--testcase", "--case", "testcase_ids"], "multiple": True},
        {"names": ["--tag", "tags"], "multiple": True},
    ]
    agent = {"names": ["--agent-url"]}
    params = [
        {**agent, "default": cli.DEFAULT_AGENT_URL},
        {"names": ["--params-file"]},
        {"names": ["--param"], "multiple": True, "metavar": "KEY=VALUE"},
    ]
    platform = {"names": ["-p", "--platform", "--board"]}
    target = [platform, {"names": ["--backend"], "type": click.Choice(backend_names())}]
    registry.group("test", help="Discover, plan and run testcase.yaml suites.")
    registry.group("test/fixtures", help="Inspect fixture types and testbeds.")
    registry.group("test/binding", help="Validate a lab binding.")
    registry.group("test/params", help="Validate required runner parameters.")

    def command(name, callback, help, options=()):
        def invoke(sdk_ctx, **kwargs):
            try:
                return callback(**kwargs)
            except SdkTestError as exc:
                raise UsageError(f"sdk test: {exc}") from exc

        registry.command(f"test/{name}", invoke, help=help, options=options)

    command("info", cli.describe_environment, "List harnesses and execution backends.")
    command("list", cli.list_tests, "Discover testcase.yaml files.", [*suite, AS_JSON])
    command(
        "plan",
        plan,
        "Validate the suite without building or allocating.",
        [*suite, *target, *params, {"names": ["--check-fixtures"], "is_flag": True}],
    )
    command(
        "run",
        run,
        "Build and execute the selected tests. Hardware cases write firmware.",
        [
            *suite,
            *target,
            *params,
            COMPILER,
            {"names": ["--no-build"], "is_flag": True, "help": "Reuse Bazel outputs."},
            {"names": ["--solution"], "is_flag": True, "help": "Use --firmware for a board suite."},
            {"names": ["--no-confirm"], "is_flag": True, "help": "Disable manual reset prompts."},
            {
                "names": ["--firmware-dir", "--firmware"],
                "help": "Reuse a product output directory.",
            },
            {"names": ["-j", "--jobs"], "type": click.IntRange(min=1), "default": 8},
            {
                "names": ["--timeout"],
                "type": click.IntRange(min=1),
                "help": "Harness timeout in seconds.",
            },
            {"names": ["-O", "--outdir", "out_dir"]},
            {"names": ["--report", "--junit", "report_path"]},
            {"names": ["--report-dir"]},
            {"names": ["--report-name"]},
            {"names": ["--report-suffix"], "default": ""},
            {"names": ["-i", "--inline-logs"], "is_flag": True},
            {"names": ["--fail-fast"], "is_flag": True},
            {"names": ["--holder"], "help": "Lab reservation owner."},
        ],
    )
    command("fixtures/types", cli.list_fixture_types, "List fixture contracts.")
    command(
        "fixtures/list",
        fixtures,
        "List fixtures from a binding file or a live agent.",
        [{"names": ["--file", "binding_file"]}, agent, platform],
    )
    command(
        "binding/check",
        cli.check_binding,
        "Validate a lab binding.",
        [{"names": ["--file", "path"], "required": True}, AS_JSON],
    )
    command(
        "params/check",
        check_params,
        "Check parameter availability.",
        [*suite, *params, {"names": ["--unused", "show_unused"], "is_flag": True}, AS_JSON],
    )


def overrides(items):
    values = {}
    for item in items:
        key, separator, value = item.partition("=")
        if not separator or not key.strip():
            raise click.UsageError("--param expects KEY=VALUE")
        values[key] = value
    return values


def fixtures(binding_file, agent_url, **kwargs):
    if binding_file and agent_url:
        raise click.UsageError("--file and --agent-url are mutually exclusive")
    return cli.list_fixtures(binding_file=binding_file, agent_url=agent_url, **kwargs)


def check_params(param, **kwargs):
    return cli.check_params(overrides=overrides(param), **kwargs)


def plan(param, **kwargs):
    return cli.describe_plan(param_overrides=overrides(param), **kwargs)


def confirm(message):
    return input(f"{message} [y/N] ").strip().lower() in ("y", "yes")


def run(param, solution, no_build, no_confirm, toolchain, **kwargs):
    if solution:
        if not kwargs["firmware_dir"] or kwargs["backend"] == "qemu":
            raise click.UsageError("--solution requires --firmware and the board backend")
        kwargs["backend"] = "board"
    return cli.run_tests(
        RunOptions(
            param_overrides=overrides(param),
            build=not (no_build or kwargs["firmware_dir"]),
            **kwargs,
        ),
        build_fn=partial(products.build, toolchain=toolchain),
        confirm=confirm if not no_confirm and sys.stdin.isatty() else None,
    )
