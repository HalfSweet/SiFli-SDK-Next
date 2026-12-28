"""Show the console of a board, explain its fault records and send typed text."""

import codecs
import json
import os
import re
import sys
import time
from bisect import bisect_right
from contextlib import contextmanager
from pathlib import Path

import click
from elftools.elf.elffile import ELFFile

from .serial57 import BAUD_RATE, DebugLink, uart_port

POLL_S = 0.05
COLORS = {"E (": "red", "W (": "yellow", "FAULT ": "red"}

EXCEPTIONS = {
    2: "NMI",
    3: "HardFault",
    4: "MemManage fault",
    5: "BusFault",
    6: "UsageFault",
    7: "SecureFault",
}
# Bits of CFSR.
CAUSES = {
    0: "instruction fetch from memory without execute permission",
    1: "data access without permission",
    3: "MPU fault while leaving an exception",
    4: "MPU fault while entering an exception, often a stack overflow",
    5: "MPU fault while saving the FPU registers",
    8: "bus error on an instruction fetch",
    9: "bus error on a data access",
    10: "bus error on an earlier write",
    11: "bus error while leaving an exception",
    12: "bus error while entering an exception, often a stack overflow",
    13: "bus error while saving the FPU registers",
    16: "undefined instruction",
    17: "jump to an address without the Thumb bit",
    18: "invalid return from an exception",
    19: "coprocessor or FPU access while it is off",
    20: "stack overflow",
    24: "unaligned access",
    25: "division by zero",
}
MMFAR_VALID, BFAR_VALID = 1 << 7, 1 << 15
NO_FRAME = 1 << 4 | 1 << 12 | 1 << 20  # The exception could not save pc and lr.
FIELD = re.compile(r"\b([a-z]+)=([0-9a-f]{8})\b")
FIELDS = {"exc", "pc", "lr", "cfsr", "hfsr", "mmfar", "bfar", "sp"}


def _images(plan: dict) -> dict[str, dict]:
    """Select the images of the main core, with the app before the bootloader it replaces."""
    images = sorted(plan["images"].items(), key=lambda item: item[0] != "app")
    return {name: image for name, image in images if image["core"] == images[0][1]["core"]}


class Symbols:
    """Find the function at an address. Each table is a sorted list of (address, size, name)."""

    def __init__(self, *tables):
        self.tables = tables

    @classmethod
    def load(cls, folder: Path, plan: dict):
        tables = []
        for name in _images(plan):
            with (folder / f"firmware_{name}.elf").open("rb") as stream:
                symbols = ELFFile(stream).get_section_by_name(".symtab")
                functions = {
                    symbol["st_value"] & ~1: (symbol["st_size"], symbol.name)
                    for symbol in (symbols.iter_symbols() if symbols else ())
                    if symbol["st_info"]["type"] == "STT_FUNC"
                }
            tables.append(sorted((address, *entry) for address, entry in functions.items()))
        return cls(*tables)

    def find(self, address: int) -> tuple[str, int] | None:
        for table in self.tables:
            index = bisect_right(table, address, key=lambda function: function[0]) - 1
            if index >= 0:
                start, size, name = table[index]
                if address < start + size:
                    return name, address - start
        return None


class Faults:
    """Collect the lines of sf_fault_print() and put the complete record into words."""

    def __init__(self, symbols: Symbols):
        self.symbols = symbols
        self.record = None

    def feed(self, line: str) -> list[str]:
        if line.startswith("FAULT "):
            self.record = {}
        fields = FIELD.findall(line)
        if self.record is None or not fields:
            self.record = None
            return []
        self.record.update((name, int(value, 16)) for name, value in fields)
        return self._explain(**self.record) if self.record.keys() == FIELDS else []

    def _explain(self, exc, pc, lr, cfsr, hfsr, mmfar, bfar, sp):
        self.record = None
        kind = EXCEPTIONS.get(exc, f"Exception {exc}")
        if exc >= 16:
            kind = f"Interrupt {exc - 16} without a handler"
        causes = [text for bit, text in CAUSES.items() if cfsr >> bit & 1]
        if hfsr & 2:
            causes.append("bus error while reading the vector table")
        address = mmfar if cfsr & MMFAR_VALID else bfar if cfsr & BFAR_VALID else None
        where = f" at {address:#010x}" if address is not None else ""
        lines = [f"{kind}: {', '.join(causes)}{where}" if causes else kind]
        if self.symbols.tables and not cfsr & NO_FRAME:
            function = self.symbols.find(pc)
            place = "in {}+{:#x}".format(*function) if function else "outside the last build"
            # lr points behind the call, which can be the last instruction of its function.
            caller = self.symbols.find((lr & ~1) - 2)
            lines.append(f"pc {place}" + (f", lr in {caller[0]}" if caller else ""))
        return lines


class Screen:
    """Print whole lines, and the start of a line as soon as the board pauses."""

    def __init__(self, faults: Faults, timestamps=False):
        self.faults = faults
        self.start = time.monotonic() if timestamps else None
        self.decoder = codecs.getincrementaldecoder("utf-8")("replace")
        self.line = ""
        self.shown = 0

    def feed(self, data: bytes):
        *complete, self.line = (self.line + self.decoder.decode(data)).split("\n")
        for line in complete:
            line = self._print(line, "\n")
            for text in self.faults.feed(line):
                click.secho(f"--- {text}", fg="cyan")
        if not data:
            self._print(self.line)

    def finish(self):
        if self.shown:
            self._print(self.line, "\n")
        self.line = ""

    def _print(self, line: str, end="") -> str:
        # A line can end with CR LF or LF CR. A CR inside it redraws the line.
        line = line.strip("\r")
        text = line[self.shown :]
        if not text and not end:
            return line
        if self.start is not None and not self.shown:
            click.echo(f"{time.monotonic() - self.start:9.3f}  ", nl=False)
        color = next((COLORS[start] for start in COLORS if line.startswith(start)), None)
        click.echo((click.style(text, fg=color) if color else text) + end, nl=False)
        self.shown = 0 if end else len(line)
        return line


@contextmanager
def _keyboard():
    """Yield a function that returns the bytes typed since its last call. Ctrl-C still works.

    Enter is a single CR as in other terminals. Firmware that polls its UART loses the
    second byte of a pair.
    """
    if not sys.stdin.isatty():
        yield lambda: b""
    elif os.name == "nt":
        import msvcrt

        def read():
            text = ""
            while msvcrt.kbhit():
                text += msvcrt.getwch()
            return text.encode()

        yield read
    else:
        import select
        import termios
        import tty

        def read():
            ready = select.select([sys.stdin], [], [], 0)[0]
            return os.read(sys.stdin.fileno(), 1024).replace(b"\n", b"\r") if ready else b""

        saved = termios.tcgetattr(sys.stdin)
        try:
            tty.setcbreak(sys.stdin)
            yield read
        finally:
            termios.tcsetattr(sys.stdin, termios.TCSADRAIN, saved)


def _note(text: str):
    click.secho(f"--- {text}", fg="cyan", err=True)


def _reopen(uart):
    """Wait until the port is back, for example after the board was plugged in again."""
    uart.close()
    while True:
        time.sleep(0.2)
        try:
            uart.open()
            return
        except OSError:
            continue


def monitor(
    port: str, folder: Path | None = None, *, baud_rate=None, reset=False, timestamps=False
):
    """Run until Ctrl-C. folder holds the last build, which names the rate and the functions."""
    symbols = Symbols()
    if folder is not None:
        plan = json.loads((folder / "firmware.plan.json").read_bytes())
        symbols = Symbols.load(folder, plan)
        for image in _images(plan).values():
            for console in image["instances"].get("console", {}).values():
                baud_rate = baud_rate or console["config"]["baud_rate"]
    screen = Screen(Faults(symbols), timestamps)
    with uart_port(port, baud_rate or BAUD_RATE) as uart, _keyboard() as typed:
        _note(f"{port} at {uart.baudrate} baud, Ctrl-C to quit")
        try:
            if reset:
                DebugLink(uart).restart()
            uart.timeout = POLL_S
            while True:
                try:
                    data = uart.read(uart.in_waiting or 1)
                    uart.write(typed())
                except OSError:
                    screen.finish()
                    _note(f"{port} is gone, waiting for it")
                    _reopen(uart)
                    _note("connected again")
                    continue
                screen.feed(data)
        except KeyboardInterrupt:
            screen.finish()
