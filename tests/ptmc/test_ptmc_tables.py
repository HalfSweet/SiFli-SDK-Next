#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Compare operand, trigger and register tables with the SDK headers."""

from __future__ import annotations

import os
import re
import sys
import unittest
from typing import Dict
from typing import List

HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.realpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "components", "ptm"))
sys.path.insert(0, HERE)

from ptmc.machine import isa  # noqa: E402
from ptmc.machine.chips import sf32lb57x as chip  # noqa: E402
from ptmc.machine.isa import Cond  # noqa: E402
from ptmc.machine.isa import Reg  # noqa: E402

import ptmc_sources  # noqa: E402

#: Group of ptm_ins.h that holds the TCM window addresses, a chip parameter and not an operand.
TCM_GROUP = "PTM_TCM"
#: Object-like macros of ptm_ins.h outside every group: the include guard.
UNGROUPED_MACROS = ["__PTM_INS_H__"]


def field_code(ins: isa.Instruction, name: str) -> int:
    """Bits the model puts in one field of an instruction."""
    field = next(field for field in isa.format_of(ins).fields if field.name == name)
    return (isa.encode(ins) & field.mask) >> field.lo


def model_operands() -> Dict[str, Dict[str, int]]:
    """Operand names the model stands for, by doxygen group of ptm_ins.h: C name -> code."""

    def target(tgt: isa.Target) -> int:
        return field_code(isa.Jmp(tgt, Reg.X, Cond.EQ, Reg.X), "tgt")

    def tested(number: int, cond: Cond) -> int:
        return field_code(isa.Jmp(isa.Rel(0), number, cond, Reg.X), "rn")

    def count(direction: isa.ShiftDir, bits: int) -> int:
        return field_code(isa.Io(isa.Shift(direction, bits)), "iocnt")

    def single(out) -> int:
        return field_code(isa.Io(om=out), "om")

    targets = {f"JMP_TCM{n}": target(isa.Tcm(n)) for n in range(isa.MAX_TCM_INDEX + 1)}
    targets.update(JMP_X=target(isa.Via(Reg.X)), JMP_Y=target(isa.Via(Reg.Y)))
    outs = {"IO_NOP": single(None)}
    outs.update({
        f"IO_OUT{ch}_{act.name}": single(isa.Out(ch, act))
        for act in isa.OutAct for ch in range(isa.CHANNELS)
    })
    shifts = range(isa.MAX_SHIFT_BITS + 1)
    return {
        "PTM_REG": {f"PTM_{name}": reg.value for name, reg in Reg.__members__.items()},
        "PTM_IO_INPUT": {f"PTM_IN{n}": tested(n, Cond.EQCH) for n in range(isa.CHANNELS)},
        "PTM_EVENT": {f"PTM_EVT{n}": tested(n, Cond.EQEVT) for n in range(isa.EVENTS)},
        "PTM_OPERATION": {f"OP_{op.name}": op.value for op in isa.Op},
        "PTM_TARGET": targets,
        "PTM_CONDITION": {f"JMP_{cond.name}": cond.value for cond in Cond},
        # the sources below 128 are the triggers of the chip, see TriggerTableTest
        "PTM_WAIT_SRC": {f"WAIT_{src.name}": src.value for src in isa.WaitSrc if src.value >= 128},
        "PTM_IO_PUSH": {f"IO_PUSH{n}": count(isa.ShiftDir.PUSH, n) for n in shifts},
        "PTM_IO_PULL": {f"IO_PULL{n}": count(isa.ShiftDir.PULL, n) for n in shifts},
        "PTM_IO_OUT": outs,
    }


def header_operands(text: str) -> Dict[str, Dict[str, int]]:
    """Operand names of ptm_ins.h by doxygen group: C name -> value.

    Without the macros of :func:`left_out`.
    """
    return {
        group: {name: ptmc_sources.c_int(body) for name, body in macros.items()}
        for group, macros in ptmc_sources.doxygen_groups(text).items()
        if group not in (ptmc_sources.UNGROUPED, TCM_GROUP)
    }


def left_out(text: str) -> Dict[str, List[str]]:
    """Object-like macros of ptm_ins.h that :func:`header_operands` does not return: group -> names."""
    groups = ptmc_sources.doxygen_groups(text)
    return {group: sorted(groups.get(group, {})) for group in (ptmc_sources.UNGROUPED, TCM_GROUP)}


def left_out_on_purpose(text: str) -> Dict[str, List[str]]:
    """What :func:`left_out` may hold: the include guard and the TCM windows ``test_tcm_windows`` reads."""
    windows = ptmc_sources.tcm_window_offsets(text)
    return {
        ptmc_sources.UNGROUPED: UNGROUPED_MACROS,
        TCM_GROUP: sorted(f"PTM1_CORE{core}_TCM" for core in windows),
    }


def table_mismatches(model: Dict[str, int], header: Dict[str, int]) -> List[str]:
    """Names that only one side has or that differ in value, one line each."""
    lines = []
    for name in sorted(set(model) | set(header)):
        if name not in header:
            lines.append(f"{name}: model {model[name]}, not in the header")
        elif name not in model:
            lines.append(f"{name}: header {header[name]}, not in the model")
        elif model[name] != header[name]:
            lines.append(f"{name}: model {model[name]}, header {header[name]}")
    return lines


def model_fields(register: str) -> ptmc_sources.Fields:
    """Bit fields of ``CCR`` / ``ICR`` / ``OCR`` in the chip module."""
    return {name: (field.lo, field.mask) for name, field in getattr(chip, register).items()}


class OperandTableTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = ptmc_sources.read_text(ptmc_sources.ptm_ins_h())
        cls.header = header_operands(cls.text)
        cls.model = model_operands()

    def test_every_operand_group_of_the_header_is_compared(self):
        self.assertEqual(sorted(self.header), sorted(self.model))
        # an operand defined where header_operands does not look would be compared with nothing
        self.assertEqual(left_out(self.text), left_out_on_purpose(self.text))

    def test_operand_names_and_values(self):
        for group, model in self.model.items():
            with self.subTest(group=group):
                self.assertEqual(table_mismatches(model, self.header.get(group, {})), [])


class TriggerTableTest(unittest.TestCase):
    def test_trigger_names_and_numbers(self):
        header = ptmc_sources.trigger_sources(ptmc_sources.read_text(ptmc_sources.ptm_h()))
        self.assertEqual(table_mismatches(chip.TRIGGERS, header), [])

    def test_the_triggers_are_the_wait_sources_below_128(self):
        sources = {src.name: src.value for src in isa.WaitSrc if src.value < 128}
        self.assertEqual(sources, {f"TRIG{n}": n for n in sorted(chip.TRIGGERS.values())})


class ChipParameterTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ptm_h = ptmc_sources.read_text(ptmc_sources.ptm_h())

    def test_core_count_and_window(self):
        found = dict(re.findall(r"\b(SF_PTM_\w+) = (\d+),", ptmc_sources.read_text(ptmc_sources.DRIVER_H)))
        self.assertEqual(chip.CORE_COUNT, int(found["SF_PTM_CORES"]))
        self.assertEqual(chip.TCM_WORDS_PER_CORE, int(found["SF_PTM_CORE_WORDS"]))

    def test_base_address(self):
        register_h = ptmc_sources.read_text(ptmc_sources.REGISTER_H)
        self.assertEqual(chip.PTM_BASE, ptmc_sources.define_value(register_h, "PTM1_BASE"))

    def test_core_registers(self):
        struct = ptmc_sources.struct_offsets(self.ptm_h, "PTM_TypeDef")
        for core in range(chip.CORE_COUNT):
            for reg in chip.CORE_REGS:
                with self.subTest(register=f"{reg}{core}"):
                    offset = chip.core_reg_addr(core, reg) - chip.PTM_BASE
                    self.assertEqual(offset, struct[f"{reg}{core}"])

    def test_tcm_windows(self):
        windows = ptmc_sources.tcm_window_offsets(ptmc_sources.read_text(ptmc_sources.ptm_ins_h()))
        for core in range(chip.CORE_COUNT):
            with self.subTest(core=core):
                self.assertEqual(chip.tcm_addr(core) - chip.PTM_BASE, windows[core])
                if core + 1 < chip.CORE_COUNT:
                    # the window ends where the header starts the next one
                    end = chip.tcm_addr(core, chip.TCM_WORDS_PER_CORE - 1) + 4
                    self.assertEqual(end - chip.PTM_BASE, windows[core + 1])

    def test_addresses_outside_the_chip_are_refused(self):
        for call in (
            lambda: chip.core_reg_addr(chip.CORE_COUNT, "CCR"),
            lambda: chip.core_reg_addr(-1, "CCR"),
            lambda: chip.core_reg_addr(0, "ISR"),
            lambda: chip.tcm_addr(chip.CORE_COUNT),
            lambda: chip.tcm_addr(0, chip.TCM_WORDS_PER_CORE),
        ):
            with self.assertRaises(ValueError):
                call()

    def test_bit_fields(self):
        for register in ("CCR", "ICR", "OCR"):
            model = model_fields(register)
            for core in range(chip.CORE_COUNT):
                with self.subTest(register=f"{register}{core}"):
                    self.assertEqual(ptmc_sources.register_fields(self.ptm_h, register, core), model)


class ReverseVerificationTest(unittest.TestCase):
    """Each test edits the text of a header in memory and expects the comparison of the tests above to report it."""

    def edited_re(self, source: str, pattern: str, repl: str) -> str:
        text = ptmc_sources.read_text(source)
        replaced, count = re.subn(pattern, repl, text, flags=re.M)
        self.assertEqual(count, 1, pattern)
        return replaced

    def test_a_renumbered_trigger_fails_the_trigger_comparison(self):
        text = self.edited_re(ptmc_sources.TREE_PTM_H,
                              r"(PTM_TRIG_GPTIM2_CH2\s+)\(11UL\)", r"\g<1>(12UL)")
        self.assertEqual(table_mismatches(chip.TRIGGERS, ptmc_sources.trigger_sources(text)),
                         ["GPTIM2_CH2: model 11, header 12"])

    def test_a_renamed_trigger_fails_the_trigger_comparison(self):
        text = self.edited_re(ptmc_sources.TREE_PTM_H,
                              r"\bPTM_TRIG_CAN1_BUSY\b", "PTM_TRIG_CAN1_IDLE")
        self.assertEqual(table_mismatches(chip.TRIGGERS, ptmc_sources.trigger_sources(text)),
                         ["CAN1_BUSY: model 23, not in the header", "CAN1_IDLE: header 23, not in the model"])

    def test_a_changed_operand_fails_the_operand_comparison(self):
        text = self.edited_re(ptmc_sources.TREE_PTM_INS_H,
                              r"^(#define\s+OP_ADD\s+)6\b", r"\g<1>7")
        self.assertEqual(table_mismatches(model_operands()["PTM_OPERATION"], header_operands(text)["PTM_OPERATION"]),
                         ["OP_ADD: model 6, header 7"])

    def test_an_operand_defined_outside_the_operand_groups_fails_the_operand_comparison(self):
        outside = ptmc_sources.read_text(ptmc_sources.TREE_PTM_INS_H) + "\n#define OP_NEW 11\n"
        self.assertEqual(left_out(outside)[ptmc_sources.UNGROUPED], ["OP_NEW"] + UNGROUPED_MACROS)
        self.assertNotEqual(left_out(outside), left_out_on_purpose(outside))
        in_tcm_group = self.edited_re(ptmc_sources.TREE_PTM_INS_H,
                                      r"^(#define\s+PTM1_CORE0_TCM\b)", r"#define OP_NEW 11\n\1")
        self.assertIn("OP_NEW", left_out(in_tcm_group)[TCM_GROUP])
        self.assertNotEqual(left_out(in_tcm_group), left_out_on_purpose(in_tcm_group))

    def test_a_moved_bit_field_fails_the_field_comparison(self):
        text = self.edited_re(ptmc_sources.TREE_PTM_H,
                              r"^(#define\s+PTM_ICR1_IRSH_Pos\s+)\(2U\)", r"\g<1>(4U)")
        self.assertEqual(ptmc_sources.register_fields(text, "ICR", 0), model_fields("ICR"))
        self.assertNotEqual(ptmc_sources.register_fields(text, "ICR", 1), model_fields("ICR"))


_REGISTER_H_BASE = re.compile(r"^#define\s+(\w+_BASE)\s+(0x[0-9a-fA-F]+)\s*$", re.M)


class PtmAddressRangeTest(unittest.TestCase):
    """The bus addresses of the PTM itself: ``PTM_SIZE`` and ``is_ptm_addr`` of the chip module.

    The headers give no size: what they describe has to lie inside, and what
    ``register.h`` puts at another base address outside.
    """

    def test_the_range_is_the_block(self):
        first, last = chip.PTM_BASE, chip.PTM_BASE + chip.PTM_SIZE - 4
        self.assertEqual([chip.is_ptm_addr(addr) for addr in (first - 4, first, last, last + 4)],
                         [False, True, True, False])
        self.assertEqual([chip.is_ptm_addr(addr) for addr in (0, 0x20000000, 0xFFFFFFFC)], [False] * 3)

    def test_the_registers_and_the_tcm_of_the_headers_lie_inside(self):
        # ptm.h and ptm_ins.h describe 8 cores, this chip has 4: the range covers all of them
        struct = ptmc_sources.struct_offsets(ptmc_sources.read_text(ptmc_sources.ptm_h()), "PTM_TypeDef")
        self.assertIn("OFIFO7", struct)
        for name, offset in struct.items():
            with self.subTest(register=name):
                self.assertTrue(chip.is_ptm_addr(chip.PTM_BASE + offset))
        windows = ptmc_sources.tcm_window_offsets(ptmc_sources.read_text(ptmc_sources.ptm_ins_h()))
        self.assertIn(7, windows)
        for core, offset in windows.items():
            with self.subTest(tcm_of_core=core):
                last_word = offset + 4 * (chip.TCM_WORDS_PER_CORE - 1)
                self.assertTrue(chip.is_ptm_addr(chip.PTM_BASE + offset))
                self.assertTrue(chip.is_ptm_addr(chip.PTM_BASE + last_word))
        for core in range(chip.CORE_COUNT):
            for reg in chip.CORE_REGS:
                self.assertTrue(chip.is_ptm_addr(chip.core_reg_addr(core, reg)))
            self.assertTrue(chip.is_ptm_addr(chip.tcm_addr(core, chip.TCM_WORDS_PER_CORE - 1)))

    def test_no_other_peripheral_lies_inside(self):
        bases = dict(_REGISTER_H_BASE.findall(ptmc_sources.read_text(ptmc_sources.REGISTER_H)))
        self.assertIn("GPTIM2_BASE", bases)
        self.assertEqual([name for name, base in bases.items() if chip.is_ptm_addr(int(base, 16))], ["PTM1_BASE"])


if __name__ == "__main__":
    unittest.main()
