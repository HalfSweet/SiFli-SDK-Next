# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""The programs of ``programs.c`` as kernel IR, with the settings their authors wrote by hand.

The delta of each program lists the permitted differences in configuration.
"""

from __future__ import annotations

import os
import sys
from dataclasses import dataclass
from dataclasses import field
from typing import Mapping
from typing import Optional
from typing import Tuple

import ptmc_kernel as k
import ptmc_sources

sys.path.insert(0, os.path.join(ptmc_sources.ROOT, "components", "ptm"))

from ptmc.diag import CallSite  # noqa: E402
from ptmc.kernel import ir  # noqa: E402
from ptmc.kernel import rules  # noqa: E402
from ptmc.machine.isa import Cond  # noqa: E402
from ptmc.machine.isa import Op  # noqa: E402
from ptmc.machine.isa import Reg  # noqa: E402


@dataclass(frozen=True)
class Program:
    name: str
    #: Its array in ``programs.c``.
    array: str
    unit: ir.Unit
    #: How the proc ends, which says where an end marker of the array comes from.
    ending: rules.Ending
    #: Fields of CCR, ICR and OCR its author sets; the others are 0.
    hand: Mapping[str, int]
    #: Field -> (derived, hand written), for every field that differs.
    delta: Mapping[str, Tuple[int, int]] = field(default_factory=dict)


# ---- the programs -------------------------------------------------------------


def _cam(line: int, col: int = 1, *calls: CallSite):
    return k.at(line, col, *calls, file="cam.ptm")


def _edge(pin: str, first: int, callee: str, lines: Tuple[int, int], call: CallSite, bind: Optional[str] = None):
    """The two waits of ``rise`` / ``fall`` of cam.ptm, inlined at ``call``."""
    return (
        k.wait(pin, first, loc=_cam(lines[0], 5, call)),
        k.wait(pin, 1 - first, bind=bind, loc=_cam(lines[1], 5, call)),
    )


def dvp() -> ir.Unit:
    """Reference kernel IR with source locations in cam.ptm."""
    fall = _edge("vsync", 1, "fall", (7, 8), CallSite("cam.ptm", 17, 9, "fall"))
    rise = _edge("pclk", 0, "rise", (2, 3), CallSite("cam.ptm", 19, 21, "rise"), bind="t")
    body = (
        k.reg("frames", Reg.X, pub=True, loc=_cam(14, 5)),
        k.loop(
            k.tick(k.clear("rx", _cam(16, 9)), loc=_cam(16, 9)),
            *fall,
            k.loop(
                *rise,
                k.if_(k.level("vsync", 1, _cam(20, 16)), [k.brk(_cam(20, 29))], loc=_cam(20, 13)),
                k.if_(k.level("hsync", 0, _cam(21, 16)), [k.cont(_cam(21, 29))], loc=_cam(21, 13)),
                k.static_assert("t", 3, loc=_cam(22, 13)),
                k.tick(k.sample("d", "rx", _cam(23, 13)), loc=_cam(23, 13)),
                loc=_cam(18, 9),
            ),
            k.tick(k.add("frames", 1, _cam(25, 9)), loc=_cam(25, 9)),
            loc=_cam(15, 5),
        ),
    )
    params = (
        k.in_("d", 8, _cam(11, 11)), k.in_("pclk", 1, _cam(11, 21)), k.in_("hsync", 1, _cam(11, 34)),
        k.in_("vsync", 1, _cam(11, 48)), k.shift_in("rx", right=True, push_every=32, block=False, loc=_cam(12, 11)),
    )
    made = k.proc(*body, params=params, name="dvp8", loc=_cam(11, 1), end=_cam(27, 1))
    bind = {"d": range(8), "pclk": 8, "hsync": 9, "vsync": 10}
    return ir.Unit(made, k.instance(made, bind, core=1, name="cam", loc=_cam(29, 1)))


def _straight() -> ir.Unit:
    return k.unit(
        k.reg("x", Reg.X), k.reg("y", Reg.Y),
        k.tick(k.assign("x", 0x1234)),
        k.tick(k.update("y", "x", Op.ADD, 1)),
        name="straight")


def _counting() -> ir.Unit:
    return k.unit(
        k.reg("n", Reg.B), k.reg("x", Reg.X, pub=True),
        k.tick(k.assign("n", 5)),
        k.loop(k.tick(k.add("x", 3)), while_=k.compare("n", Cond.NEQDEC, k.ZERO)),
        name="counting")


def _delay() -> ir.Unit:
    return k.unit(k.loop(k.idle(101)), name="delay")


def _sample() -> ir.Unit:
    return k.unit(
        k.tick(k.sample("d", "rx")),
        params=[k.in_("d", 8), k.shift_in("rx", right=True, push_every=8)], name="sample")


def _master() -> ir.Unit:
    return k.unit(
        k.reg("x", Reg.X),
        k.tick(k.assign("x", 0x22)),
        k.wait(ir.EventRef("helper"), 1),
        k.idle(1),
        params=[k.event("helper")], bind={"helper": 1}, core=0, name="master")


def _helper() -> ir.Unit:
    return k.unit(
        k.reg("x", Reg.X), k.reg("y", Reg.Y, pub=True),
        k.loop(
            k.tick(k.set_events("helper")),
            k.tick(k.assign("x", 1)),
            k.tick(k.add("y", 1)),
        ),
        params=[k.event("helper")], bind={"helper": 1}, core=1, name="helper")


def _fault() -> ir.Unit:
    # PTM_LDM(PTM_X, 0xDEADBEEFU): the macro keeps bits 30..2 of the address, which is this one
    return k.unit(k.reg("x", Reg.X), k.tick(k.load("x", 0x5EADBEEC)), name="fault")


def _recovery() -> ir.Unit:
    return k.unit(k.reg("x", Reg.X), k.tick(k.assign("x", 0x22)), name="recovery")


def _endless() -> ir.Unit:
    return k.unit(
        k.reg("x", Reg.X, pub=True),
        k.tick(k.assign("x", 0)),
        k.loop(k.tick(k.add("x", 1))),
        psc=255, name="endless")


CORPUS: Tuple[Program, ...] = (
    Program("DVP capture", "dvp", dvp(), rules.Ending.WRAP,
            {"REP": 255, "END0": 9, "IFIFO": 1, "IAUTO": 1, "IRSH": 1}),
    Program("straight line", "straight", _straight(), rules.Ending.LAST, {"END0": 1}),
    # the PTM_WAIT(0, 0, 0) of the array is the end marker
    Program("counting loop", "counting", _counting(), rules.Ending.MARKER, {"END0": 3}),
    # The array loops through its own JMP, so the proc has no end address; its author also restarts
    # it through END0 and REP, and enables the OFIFO the CPU side fills.
    Program("delay loop", "delay", _delay(), rules.Ending.NEVER, {"REP": 255, "END0": 1, "OFIFO": 1},
            {"REP": (0, 255), "END0": (0, 1), "OFIFO": (0, 1)}),
    Program("sample", "sample", _sample(), rules.Ending.MARKER,
            {"END0": 1, "IFIFO": 1, "IAUTO": 1, "IRSH": 1, "ILIMIT": 8}),
    # the end marker is written out, as the wait before it would otherwise end the proc
    Program("master", "master", _master(), rules.Ending.LAST, {"END0": 2}),
    Program("helper", "helper", _helper(), rules.Ending.WRAP, {"REP": 255, "END0": 2}),
    Program("fault", "fault", _fault(), rules.Ending.MARKER, {"END0": 1}),
    Program("recovery", "recovery", _recovery(), rules.Ending.MARKER, {"END0": 1}),
    Program("endless counting", "endless", _endless(), rules.Ending.NEVER, {"PSC": 255}),
)
