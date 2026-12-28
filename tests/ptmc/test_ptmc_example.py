#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Compare what the interpreters compute for the example with the values its C code checks."""

from __future__ import annotations

import dataclasses
import os
import re
import sys
import unittest
from typing import Dict
from typing import List
from typing import Tuple

HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.realpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "components", "ptm"))

from ptmc import driver  # noqa: E402
from ptmc import frontend  # noqa: E402
from ptmc import pipeline  # noqa: E402
from ptmc.kernel import interp as source_interp  # noqa: E402
from ptmc.machine import interp as machine_interp  # noqa: E402
from ptmc.machine.chips import sf32lb57x as chip  # noqa: E402
from ptmc.machine.env import Finished  # noqa: E402
from ptmc.machine.env import ScriptedEnv  # noqa: E402
from ptmc.machine.env import Unfinished  # noqa: E402
from ptmc.machine.isa import Reg  # noqa: E402
from ptmc.machine.state import EntryState  # noqa: E402
from ptmc.verify import dynamic  # noqa: E402

SRC = os.path.join(ROOT, "examples", "sf32lb57_lcd_ptm")
#: Ticks a program of the example has to finish in.
LIMIT = 100000
#: The program of the example that runs from RAM; the others run from the TCM and end.
IN_RAM = "checksum"
#: Ticks the program in RAM runs on the interpreters, some ten rounds.
RAM_LIMIT = 2000
#: Byte address of the table of the program in RAM on the interpreters, past its buffer at ``dynamic.RAM_BASE``.
TABLE_BASE = chip.HPSYS_RAM0_BASE + 0x2000
_FIELDS = {Reg.X: "x", Reg.Y: "y", Reg.A: "a", Reg.B: "b"}


def read(path: str) -> str:
    with open(path, encoding="utf-8") as stream:
        return stream.read()


def main_c() -> str:
    return read(os.path.join(SRC, "main.c"))


def given(stem: str) -> Dict[str, int]:
    """Pub reg -> entry value, from the call of ``run()`` for the program."""
    call = re.search(rf"\brun\(&ptmp_{stem}, PTMP_{stem.upper()}_REG_(\w+), (\d+),", main_c())
    if call is None:
        raise AssertionError(f"main.c does not run {stem}")
    return {call.group(1).lower(): int(call.group(2))}


def checked() -> Dict[str, int]:
    """Variable -> value, from the ``CHECK`` that follows the runs."""
    line = re.search(r"CHECK\((total == [^;]*)\);", main_c()).group(1)
    return {name: int(value) for name, value in re.findall(r"(\w+) == (\d+)", line)}


def programs() -> List[str]:
    return sorted(name[:-len(driver.SUFFIX)] for name in os.listdir(SRC) if name.endswith(driver.SUFFIX))


def ending() -> List[str]:
    """The programs of the example that run from the TCM and end."""
    return [stem for stem in programs() if stem != IN_RAM]


def table() -> List[int]:
    """The words of ``table`` in ``main.c``, then the word the sum goes to."""
    size, words = re.search(r"\btable\[(\d+)\] = \{([^}]*)\}", main_c()).groups()
    values = [int(word, 0) for word in words.split(",") if word.strip()]
    return values + [0] * (int(size) - len(values))


class ExampleTest(unittest.TestCase):
    def run_both(self, stem: str) -> Tuple[Dict[str, int], Dict[str, int]]:
        """Pub reg -> value at the end of the run, for the instruction level and the source level interpreter."""
        text = read(os.path.join(SRC, stem + ".ptm"))
        unit = frontend.translate(text, stem + ".ptm")
        image = pipeline.build(unit)
        pub = dict(image.pub)
        entry = dataclasses.replace(EntryState.after_reset(), **{_FIELDS[pub[name]]: value
                                                                for name, value in given(stem).items()})
        config = image.config
        machine = machine_interp.run(image.words, config.ccr_value, config.icr_value, config.ocr_value, entry,
                                     ScriptedEnv(), LIMIT, core=image.core or 0)
        source = source_interp.run(unit, entry, ScriptedEnv(), LIMIT)
        values = []
        for result in (machine, source):
            self.assertIsInstance(result.outcome, Finished, stem)
            values.append({name: getattr(result.final, _FIELDS[place]) for name, place in image.pub})
        return values[0], values[1]

    def test_the_values_main_c_checks_are_those_of_the_interpreters(self):
        found = {}
        for stem in ending():
            machine, source = self.run_both(stem)
            self.assertEqual(machine, source, stem)
            found.update(machine)
        self.assertEqual(checked(), found)

    def test_the_sum_main_c_checks_is_the_one_the_program_in_ram_writes(self):
        text = read(os.path.join(SRC, IN_RAM + ".ptm"))
        unit = frontend.translate(text, IN_RAM + ".ptm")
        image = pipeline.build(unit)
        words = table()
        memory = {TABLE_BASE + 4 * index: word for index, word in enumerate(words)}
        pub = dict(image.pub)
        entry = dataclasses.replace(EntryState.after_reset(), **{_FIELDS[pub["table"]]: TABLE_BASE})
        config = image.config
        machine = machine_interp.run(dynamic.patched(image, dynamic.RAM_BASE), config.ccr_value, config.icr_value,
                                     config.ocr_value, entry, ScriptedEnv(memory=memory), RAM_LIMIT,
                                     core=image.core or 0, pub=[place for _name, place in image.pub], ram=image.ram,
                                     ram_base=dynamic.RAM_BASE)
        source = source_interp.run(unit, entry, ScriptedEnv(memory=memory), RAM_LIMIT)
        self.assertIsInstance(machine.outcome, Unfinished)
        self.assertEqual(machine.outcome, source.outcome)
        self.assertEqual(machine.trace, source.trace)
        writes = [tick.bus for tick in machine.trace if tick.bus is not None and tick.bus.write]
        self.assertGreaterEqual(len(writes), 2, "the program has to write its sum in more than one round")
        self.assertEqual({access.addr for access in writes}, {TABLE_BASE + 4 * (len(words) - 1)},
                         "the program writes the word after the table of main.c, and only it")
        self.assertEqual(len({access.data for access in writes}), 1, "every round writes the same sum")
        # `rounds` counts a round after its write
        self.assertIn(getattr(machine.final, _FIELDS[pub["rounds"]]), (len(writes) - 1, len(writes)))

        self.assertIn(f"CHECK(table[{len(words) - 1}] == {writes[0].data:#x} &&", main_c())


if __name__ == "__main__":
    unittest.main()
