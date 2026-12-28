# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Lab Agent entry point.

Run it on the machine the boards are plugged into::

    sdk.py lab-agent --config runner.local.yaml

``--check`` and ``--list`` exist so that a mis-wired lab is discovered while
someone is looking at it, rather than from a failed nightly run.
"""

from __future__ import annotations

import logging
import os
import sys
from typing import List
from typing import Optional


def _bootstrap_import_path() -> None:
    """Make ``import lab_agent`` and ``import sdk_test`` work when run as a file.

    ``python tools/lab_agent/runner.py`` puts ``tools/lab_agent`` on ``sys.path``,
    not ``tools/``, so the package's own siblings would be unimportable. Adding
    ``tools/`` fixes both at once.
    """
    tools_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for directory in (os.path.dirname(tools_dir), tools_dir):
        if directory not in sys.path:
            sys.path.insert(0, directory)


_bootstrap_import_path()

from sdk_test.errors import SdkTestError  # noqa: E402
from lab_agent.config import find_jlink  # noqa: E402
from lab_agent.config import load_runner_config  # noqa: E402
from lab_agent.errors import LabAgentError  # noqa: E402
from lab_agent.server import LabAgentServer  # noqa: E402
from lab_agent.testbed import LabManager  # noqa: E402
from lab_agent.testbed import TestBedRuntime  # noqa: E402


def _configure_logging(verbose: bool) -> logging.Logger:
    logger = logging.getLogger("lab_agent")
    logger.setLevel(logging.DEBUG if verbose else logging.INFO)
    if not logger.handlers:
        handler = logging.StreamHandler()
        handler.setFormatter(
            logging.Formatter("%(asctime)s %(levelname)-7s %(message)s", "%H:%M:%S")
        )
        logger.addHandler(handler)
    return logger


def _print_testbeds(manager: LabManager) -> None:
    testbeds = manager.list()
    if not testbeds:
        print("No testbeds configured.")
        return

    print(f"{len(testbeds)} testbed(s):")
    for testbed in testbeds:
        console = testbed["console"]
        console_text = (
            f"{console['port']} @ {console['baud']}" if console else "no console"
        )
        fixtures = ", ".join(testbed["fixtures"]) or "none"
        consoles = (
            ", ".join(
                f"{item['name']}={item['port']}@{item['baud']}"
                for item in testbed.get("consoles") or []
            )
            or "none"
        )
        print(f"  {testbed['id']}")
        print(f"    platform   : {testbed['platform']}")
        print(f"    console    : {console_text}")
        print(f"    consoles   : {consoles}")
        print(f"    fixtures   : {fixtures}")
        if testbed["busy"]:
            print(f"    BUSY       : held by {testbed['holder']}")


def _run_checks(manager: LabManager, logger: logging.Logger) -> List[str]:
    """Return a list of human-readable problems. Empty means the lab looks sane."""
    problems: List[str] = []

    for warning in manager.config.check():
        problems.append(f"[warn] {warning}")

    if not manager.ids():
        problems.append("[warn] no testbeds configured; the agent will serve nothing")

    # A lab of UART-downloaded, manually-reset boards needs no probe at all, so
    # neither the locator nor the per-testbed probe build may run for it -- an
    # unconditional `Cannot find the J-Link commander` would be the only thing
    # `--check` ever reported, and the useful warnings underneath it would never
    # be read. A testbed whose flash or reset still goes through the probe is
    # checked exactly as before, so a genuine misconfiguration is not hidden.
    runtimes = [manager.get(testbed_id) for testbed_id in manager.ids()]
    wants_probe: List[TestBedRuntime] = []
    for runtime in runtimes:
        try:
            if runtime.needs_jlink():
                wants_probe.append(runtime)
        except LabAgentError as exc:
            problems.append(f"[warn] {runtime.testbed.id}: {exc}")

    if wants_probe:
        try:
            find_jlink(manager.config.settings.jlink_exe)
        except LabAgentError as exc:
            problems.append(f"[warn] {exc}")

    try:
        from serial import __version__ as pyserial_version  # noqa: F401

        logger.debug("pyserial %s available", pyserial_version)
    except ImportError:
        problems.append(
            "[warn] pyserial is not installed; no console can be opened "
            "(pip install pyserial)"
        )

    for runtime in wants_probe:
        try:
            runtime.jlink()
        except LabAgentError as exc:
            problems.append(f"[warn] {runtime.testbed.id}: {exc}")

    return problems


def main(argv: Optional[List[str]] = None) -> int:
    """Expose the same options when the service runs outside sdk.py."""
    import click

    from sdk_py_actions.cli.registry import OptionSpec
    from sdk_py_actions.lab_ext import OPTIONS

    params = [OptionSpec.from_dict(option).to_click_param() for option in OPTIONS]
    command = click.Command("lab_agent", callback=run, params=params)
    try:
        return command.main(args=argv, standalone_mode=False)
    except click.ClickException as exc:
        exc.show()
        return exc.exit_code


def run(config_path, host, port, list_only, check, verbose) -> int:
    logger = _configure_logging(verbose)

    try:
        config = load_runner_config(config_path)
    except (LabAgentError, SdkTestError) as exc:
        logger.error("%s", exc)
        return 2

    # A testbed disabled by a contract violation is announced by name and reason:
    # it will be missing from `GET /testbeds`, and "why is my board not there"
    # must not require reading the binding file.
    for testbed_id, reasons in config.rejected:
        for reason in reasons:
            logger.warning("testbed %s is disabled: %s", testbed_id, reason)
    for warning in config.contract_warnings:
        logger.warning("%s", warning)

    if host:
        config.settings.host = host
    if port:
        config.settings.port = port

    sdk_root = os.environ.get("SIFLI_SDK_PATH")
    manager = LabManager(config, sdk_root=sdk_root)

    if list_only:
        _print_testbeds(manager)
        return 0

    if check:
        problems = _run_checks(manager, logger)
        for problem in problems:
            print(problem)
        if not problems:
            print("Configuration OK.")
        return 0

    server = LabAgentServer(manager, logger=logger)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        logger.info("Interrupted; releasing testbeds")
        server.stop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
