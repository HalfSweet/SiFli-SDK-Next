"""Convert the compile actions of a build for editors."""

import json
import unittest
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from tools import compile_commands

GCC = "external/gcc+/bin/arm-none-eabi-gcc"


def graph(*actions):
    """Each action is (configuration, target, mnemonic, arguments)."""
    return {
        "configuration": [{"id": 1, "isTool": True}, {"id": 2}, {"id": 3}],
        "targets": [
            {"id": 1, "label": "//:firmware_bootloader_linked"},
            {"id": 2, "label": "//:firmware_app_linked"},
            {"id": 3, "label": "@@sdk+//:library"},
        ],
        "actions": [
            {"configurationId": c, "targetId": t, "mnemonic": m, "arguments": a}
            for c, t, m, a in actions
        ],
    }


class CompileCommandsTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.workspace, self.sdk = self.root / "app", self.root / "sdk"
        (self.workspace / ".sdk/bazel/external").mkdir(parents=True)
        self.sdk.mkdir()
        (self.workspace / ".sdk/bazel/external/sdk+").symlink_to(self.sdk)

    def test_app_flags_and_original_paths(self):
        source = "external/sdk+/log.c"
        boot = [GCC, "-DBOOT", "-c", source]
        app = [
            GCC,
            "-nostdinc",
            "-isystem",
            "external/gcc+/include",
            "-fno-canonical-system-headers",
        ]
        app += ["-iquote", "external/sdk+", "-Ibazel-out/cfg/bin", "-DAPP", "-c", source]
        entries = compile_commands.entries(
            graph(
                (1, 3, "CppCompile", ["clang", "-c", "tool.c"]),
                (2, 3, "CppCompile", boot),
                (2, 1, "CppLink", []),
                (3, 3, "CppCompile", app),
                (3, 3, "CppCompile", [GCC, "-c", "main.c"]),
                (3, 2, "CppLink", []),
            ),
            self.workspace,
        )
        log = str(self.sdk / "log.c")
        self.assertEqual(entries.keys(), {log, str(self.workspace / "main.c")})
        base = self.workspace / ".sdk/bazel"
        self.assertEqual(
            entries[log]["arguments"],
            [
                str(base / GCC),
                "-iquote",
                str(self.sdk),
                f"-I{base}/execroot/_main/bazel-out/cfg/bin",
                "-DAPP",
                "-c",
                log,
            ],
        )

    def test_products_accumulate_and_an_unchanged_file_keeps_its_date(self):
        path, database = self.workspace / "build/compile_commands.json", {}
        with patch("tools.compile_commands.bazel") as bazel:
            for source in ("one.c", "two.c", "two.c"):
                bazel.return_value = json.dumps(graph((3, 3, "CppCompile", [GCC, "-c", source])))
                before = path.stat().st_ino if path.exists() else None
                compile_commands.update(self.workspace, ["//:firmware"], [], "gcc", database)
            self.assertEqual(path.stat().st_ino, before)
            files = [Path(entry["file"]).name for entry in json.loads(path.read_text())]
            self.assertEqual(files, ["one.c", "two.c"])
            # The firmware is fine without a database, so a failure is only a message.
            bazel.return_value = "{"
            with redirect_stderr(StringIO()) as log:
                compile_commands.update(self.workspace, ["//:firmware"], [], "gcc", database)
            self.assertIn("compile_commands.json is not up to date", log.getvalue())


if __name__ == "__main__":
    unittest.main()
