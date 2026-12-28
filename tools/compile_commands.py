"""Keep the compilation database for editors in step with the last build."""

import json
import re
import subprocess
import sys
import tempfile
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path

from .artifacts import build_directory
from .bazel import BAZEL_OUTPUT_BASE, bazel
from .config import ConfigError
from .project import BUILD_DIR

FILE = "compile_commands.json"

# Paths below these directories exist only in Bazel's execution root.
_BAZEL_PATH = re.compile(r"(-I|-isystem|-iquote|--sysroot=|)(?:external/([^/]+)|(bazel-out))(/.*|)")
# Editors use the headers of their own compiler. Only GCC knows the second option.
_DROPPED = {"-nostdinc", "-fno-canonical-system-headers"}


def _translate(argument: str, base: Path) -> str:
    """Point a Bazel path at the real file, so that editors open the original source."""
    match = _BAZEL_PATH.fullmatch(argument)
    if not match:
        return argument
    flag, repository, _, rest = match.groups()
    root = (
        (base / "external" / repository).resolve()
        if repository
        else base / "execroot/_main/bazel-out"
    )
    return f"{flag}{root}{rest}"


def _arguments(command: list[str], base: Path) -> list[str]:
    """Leave out what only the firmware compiler understands, such as its built-in headers."""
    compiler = "/".join(command[0].split("/")[:2]) + "/"
    arguments = []
    for argument in command:
        if arguments[-1:] == ["-isystem"] and argument.startswith(compiler):
            arguments.pop()
        elif argument not in _DROPPED:
            arguments.append(_translate(argument, base))
    return arguments


def entries(graph: dict, workspace: Path) -> dict[str, dict]:
    """Convert compile actions to one entry per source. The flags of the app image win."""
    base = workspace / BAZEL_OUTPUT_BASE
    tools = {item["id"] for item in graph["configuration"] if item.get("isTool")}
    labels = {target["id"]: target["label"] for target in graph["targets"]}
    actions = [a for a in graph["actions"] if a["configurationId"] not in tools]
    app = {
        action["configurationId"]
        for action in actions
        if action["mnemonic"] == "CppLink" and labels[action["targetId"]].endswith("_app_linked")
    }
    database = {}
    for action in sorted(actions, key=lambda action: action["configurationId"] not in app):
        if action["mnemonic"] != "CppCompile":
            continue
        arguments = _arguments(action["arguments"], base)
        source = str(workspace / arguments[arguments.index("-c") + 1])
        entry = {"directory": str(workspace), "file": source, "arguments": arguments}
        database.setdefault(source, entry)
    return database


def update(workspace: Path, labels, flags, toolchain, database: dict[str, dict], *, quiet=False):
    """Add the sources of these products to database and write it. Never fail the build."""
    workspace = workspace.resolve()
    query = f'mnemonic("Cpp(Compile|Link)", deps(set({" ".join(labels)})))'
    options = ["--output=jsonproto", "--include_artifacts=false", *flags]
    log = StringIO()
    try:
        with redirect_stderr(log):
            graph = bazel(
                "aquery", query, *options, cwd=workspace, capture=True, toolchain=toolchain
            )
        for source, entry in entries(json.loads(graph), workspace).items():
            database.setdefault(source, entry)
        _write(workspace, json.dumps([database[name] for name in sorted(database)], indent=1))
    except (subprocess.CalledProcessError, ConfigError, OSError, ValueError, KeyError) as exc:
        if not quiet:
            detail = next((line for line in log.getvalue().splitlines() if "ERROR" in line), exc)
            print(f"{FILE} is not up to date: {detail}", file=sys.stderr)


def _write(workspace: Path, text: str) -> None:
    folder = build_directory(workspace / BUILD_DIR)
    path = folder / FILE
    # An unchanged file keeps its date, so editors do not index the sources again.
    if path.is_file() and path.read_text(encoding="utf-8") == text:
        return
    folder.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder) as directory:
        staged = Path(directory) / FILE
        staged.write_text(text, encoding="utf-8")
        staged.replace(path)


def remove(workspace: Path) -> None:
    """Drop the database together with the Bazel files it points to."""
    (build_directory(workspace / BUILD_DIR) / FILE).unlink(missing_ok=True)
