"""Show a console without a board."""

import json
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from tools.monitor import Faults, Screen, Symbols, monitor

SYMBOLS = Symbols([(0x1000, 0x20, "app_main"), (0x1020, 0x10, "crash")], [(0x1000, 0x90, "boot")])
FAULT = (
    b"\n\rFAULT exc=00000003 pc=%08x lr=%08x\n\r"
    b" cfsr=%08x hfsr=40000000 mmfar=e000ed34\n\r bfar=50000000 sp=20000ad8\n\r"
)


class FakeUart:
    """Play back chunks. An exception stands for a lost USB device."""

    baudrate, in_waiting = 115200, 0

    def __init__(self, *chunks):
        self.chunks, self.opened = list(chunks), 0

    def __enter__(self):
        return self

    def __exit__(self, *_):
        pass

    def read(self, _size):
        if not self.chunks:
            raise KeyboardInterrupt
        chunk = self.chunks.pop(0)
        if isinstance(chunk, Exception):
            raise chunk
        return chunk

    def write(self, _data=b""):
        pass

    close = write

    def open(self):
        self.opened += 1
        if self.opened == 1:
            raise OSError("still missing")


class MonitorTests(unittest.TestCase):
    def show(self, *chunks, symbols=SYMBOLS):
        screen = Screen(Faults(symbols))
        with redirect_stdout(StringIO()) as out:
            for chunk in chunks:
                screen.feed(chunk)
        return out.getvalue()

    def test_lines_and_prompts_survive_any_split(self):
        text = "I (a) 你好\r\nname> ".encode()
        chunks = [part for byte in text for part in (bytes([byte]), b"")]
        self.assertEqual(self.show(*chunks), "I (a) 你好\nname> ")
        self.assertEqual(self.show(b"10%", b"", b"\r20%\n"), "10%\r20%\n")

    def test_fault_records_name_the_cause_and_the_functions(self):
        # lr points behind a call at the end of app_main.
        shown = self.show(FAULT % (0x1024, 0x1021, 0x8200))
        self.assertIn("--- HardFault: bus error on a data access at 0x50000000\n", shown)
        self.assertIn("--- pc in crash+0x4, lr in app_main\n", shown)
        # The exception could not store pc and lr.
        shown = self.show(FAULT % (0x1024, 0x1021, 1 << 20))
        self.assertIn("--- HardFault: stack overflow\n", shown)
        self.assertNotIn("pc in", shown)
        shown = self.show(FAULT % (0x9000, 0xFFFFFFBD, 1 << 16))
        self.assertIn("--- pc outside the last build\n", shown)
        self.assertNotIn("---", self.show(FAULT.split(b"bfar")[0], b"\nI (a) go on bfar=0\n"))

    def test_build_selects_the_rate_and_a_lost_port_comes_back(self):
        uart = FakeUart(b"one\n", OSError("gone"), b"two\n")
        with TemporaryDirectory() as folder:
            console = {"main": {"config": {"baud_rate": 115200}}}
            plan = {"images": {"app": {"core": "hcpu", "instances": {"console": console}}}}
            (Path(folder) / "firmware.plan.json").write_text(json.dumps(plan))
            with (
                patch("tools.monitor.uart_port", return_value=uart) as connect,
                patch("tools.monitor.Symbols.load", return_value=SYMBOLS),
                patch("tools.monitor.time.sleep"),
                redirect_stdout(StringIO()) as out,
                redirect_stderr(StringIO()) as notes,
            ):
                monitor("port", Path(folder))
        connect.assert_called_once_with("port", 115200)
        self.assertEqual(out.getvalue(), "one\ntwo\n")
        self.assertIn("port is gone", notes.getvalue())
        self.assertEqual(uart.opened, 2)


if __name__ == "__main__":
    unittest.main()
