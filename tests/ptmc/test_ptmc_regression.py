#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Compare compiler output with handwritten PTM programs and register settings.

Regenerate golden/ptm_programs.json with python tests/ptmc/regen_golden.py
after reviewing changes to the original initializers or ptm_ins.h.
"""

from __future__ import annotations

import os
import sys
import unittest
from typing import Dict
from typing import Mapping
from typing import Tuple

HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.realpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "components", "ptm"))
sys.path.insert(0, HERE)

import ptmc_corpus  # noqa: E402
import ptmc_host_c  # noqa: E402
import ptmc_kernel as k  # noqa: E402
import ptmc_programs  # noqa: E402
import ptmc_sources  # noqa: E402

from ptmc import pipeline  # noqa: E402
from ptmc.kernel.rules import Ending  # noqa: E402
from ptmc.machine import isa  # noqa: E402
from ptmc.machine.env import Unfinished  # noqa: E402
from ptmc.machine.state import EntryState  # noqa: E402

_CC = ptmc_host_c.find_cc()


def derived(image) -> Dict[str, int]:
    return {**image.config.ccr, **image.config.icr, **image.config.ocr}


def delta(image, hand: Mapping[str, int]) -> Dict[str, Tuple[int, int]]:
    """Field -> (derived, hand written), for the fields that differ."""
    return {name: (value, hand.get(name, 0)) for name, value in derived(image).items() if value != hand.get(name, 0)}


class RegressionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.golden = ptmc_programs.load_golden()
        cls.images = {program.name: pipeline.build(program.unit) for program in ptmc_corpus.CORPUS}

    def test_the_corpus_matches_the_golden_file(self):
        self.assertEqual(sorted(program.array for program in ptmc_corpus.CORPUS), sorted(self.golden["programs"]))

    def test_every_program_lays_out_to_the_words_of_the_golden_file(self):
        for program in ptmc_corpus.CORPUS:
            expected = ptmc_programs.golden_words(self.golden, program.array)
            self.assertEqual(list(self.images[program.name].words), expected, program.name)

    @unittest.skipIf(_CC is None, ptmc_host_c.NO_CC)
    def test_every_program_lays_out_to_the_words_the_c_compiler_builds(self):
        for program in ptmc_corpus.CORPUS:
            compiled = ptmc_programs.compiled_words(program.array, _CC)
            self.assertEqual(list(self.images[program.name].words), compiled, program.name)
            self.assertEqual(ptmc_programs.golden_words(self.golden, program.array), compiled,
                             f"{program.name}: the golden file is not what the compiler builds now")

    def test_the_configuration_is_the_hand_written_one_or_differs_as_recorded(self):
        for program in ptmc_corpus.CORPUS:
            image = self.images[program.name]
            self.assertLessEqual(set(program.hand), set(derived(image)), program.name)
            self.assertEqual(delta(image, program.hand), dict(program.delta), program.name)

    def test_the_delay_loop_is_the_one_program_whose_configuration_differs(self):
        differing = {program.name: dict(program.delta) for program in ptmc_corpus.CORPUS if program.delta}
        # derived: no end address, as the JMP of the program is the loop; hand written: END0 on the JMP and
        # REP = 255, and the OFIFO the CPU side of the example fills
        self.assertEqual(differing, {"delay loop": {"REP": (0, 255), "END0": (0, 1), "OFIFO": (0, 1)}})

    def test_every_program_ends_the_way_its_entry_says(self):
        endings = {program.name: self.images[program.name].shape.ending for program in ptmc_corpus.CORPUS}
        self.assertEqual(endings, {program.name: program.ending for program in ptmc_corpus.CORPUS})
        # the PTM_WAIT(0, 0, 0) of these arrays is the end marker the proc gets, not a statement of it
        end_marker = isa.encode(isa.Wait(isa.WaitSrc.TRIG0, 0, 0))
        for name in ("counting loop", "sample", "fault", "recovery"):
            self.assertIs(endings[name], Ending.MARKER)
            self.assertEqual(self.images[name].words[-1], end_marker)
        # the master writes it as `idle 1`: a proc that ends in a wait has no marker
        self.assertIs(endings["master"], Ending.LAST)
        self.assertEqual(self.images["master"].words[-1], end_marker)
        self.assertEqual({name for name, ending in endings.items() if ending is Ending.WRAP}, {"DVP capture", "helper"})

    def test_the_dvp_program(self):
        image = self.images["DVP capture"]
        self.assertEqual(k.hex_words(image),
                         "361F0000 01EA0000 00EA0000 00E80000 01E80000 22EA0004 22F903FD 40000028 20FF03FB 36000001")
        self.assertEqual(image.config.ccr, {"PSC": 0, "REP": 255, "END0": 9, "END1": 0})
        self.assertEqual(image.config.icr,
                         {"IFIFO": 1, "IAUTO": 1, "IRSH": 1, "IBLOCK": 0, "IBASE": 0, "ISHIFT": 0, "ILIMIT": 0})
        self.assertEqual(image.config.ocr_value, 0)
        # two frames of four bytes, as test_ptmc_interp.DvpCaptureTest runs the array of the driver
        pins = ptmc_programs.dvp_pins(ptmc_programs.dvp_slots((0x11, 0x22, 0x33, 0x44), (0xA1, 0xA2, 0xA3, 0xA4)))
        result = k.run(image, limit=17 * ptmc_programs.DVP_PERIOD, entry=EntryState(x=7), pins=pins)
        pushed = [(obs.tick, obs.ififo_pushed) for obs in result.trace if obs.ififo_pushed is not None]
        self.assertEqual(pushed, [(47, 0x44332211), (111, 0xA4A3A2A1)])
        self.assertEqual(result.outcome, Unfinished(17 * ptmc_programs.DVP_PERIOD))
        # `frames` is exported: one frame is counted by tick 62, the second by tick 126
        self.assertEqual([result.trace[tick].pub for tick in (61, 62, 126)], [(7,), (8,), (9,)])


class GoldenFileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.golden = ptmc_programs.load_golden()

    def test_words_compiled_from_another_initializer_are_not_used(self):
        array = "counting"
        _fingerprint, words = self.golden["programs"][array]
        self.assertEqual(ptmc_programs.golden_words(self.golden, array), words)
        stale = {"header": self.golden["header"], "programs": {array: ("0" * 64, words)}}
        with self.assertRaisesRegex(LookupError, "initializer"):
            ptmc_programs.golden_words(stale, array)
        with self.assertRaisesRegex(LookupError, "ptm_ins.h"):
            ptmc_programs.golden_words({"header": "0" * 64, "programs": self.golden["programs"]}, array)
        with self.assertRaisesRegex(LookupError, "not in the golden file"):
            ptmc_programs.golden_words(self.golden, "counting_2")

    def test_the_fingerprint_follows_the_code_and_not_its_comments(self):
        text = ptmc_sources.read_text(ptmc_sources.ptm_ins_h())
        self.assertEqual(ptmc_programs.header_fingerprint(text), self.golden["header"])
        self.assertEqual(ptmc_programs.header_fingerprint(text + "\n/* a comment */\n\n"), self.golden["header"])
        changed = text.replace("#define OP_ADD", "#define OP_ADD_RENAMED", 1)
        self.assertNotEqual(changed, text)
        self.assertNotEqual(ptmc_programs.header_fingerprint(changed), self.golden["header"])

    def test_the_compiler_cuts_the_address_the_model_refuses(self):
        # the corpus writes the address the macro makes of 0xDEADBEEF; the model does not encode the original
        fault = next(program for program in ptmc_corpus.CORPUS if program.name == "fault")
        self.assertEqual(k.hex_words(pipeline.build(fault.unit)), "97AB6FBB 00000000")
        with self.assertRaises(ValueError):
            ptmc_programs.words(fault.array)


if __name__ == "__main__":
    unittest.main()
