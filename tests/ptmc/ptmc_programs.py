# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Read the PTM macro calls of ``programs.c`` and build register values and DVP input waveforms.

The C compiler of the host supplies the reference words, including calls the
model refuses. The golden file preserves those words.
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import sys
from typing import Any
from typing import Callable
from typing import Dict
from typing import List
from typing import Sequence
from typing import Tuple

import ptmc_macros
import ptmc_sources

sys.path.insert(0, os.path.join(ptmc_sources.ROOT, "components", "ptm"))

from ptmc.machine.chips import sf32lb57x as chip  # noqa: E402

SOURCE = os.path.join(os.path.dirname(__file__), "programs.c")
GOLDEN = os.path.join(os.path.dirname(__file__), "golden", "ptm_programs.json")

_COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
_CALL = re.compile(r"\b(PTM_(?:SET|JMP|WAIT|IO|LDM|STM|LDR|STR))\s*\(")


def _operand_names() -> Dict[str, int]:
    """Object-like macros of ptm_ins.h that are integer constants: name -> value."""
    names = {}
    for name, body in ptmc_sources.object_macros(ptmc_sources.read_text(ptmc_sources.ptm_ins_h())).items():
        try:
            names[name] = ptmc_sources.c_int(body)
        except ValueError:
            pass
    return names


def _arguments(text: str, start: int) -> Tuple[List[str], int]:
    """Arguments of the call whose ``(`` is just before ``start``, and the index after its ``)``."""
    depth = 1
    args = [""]
    index = start
    while depth:
        char = text[index]
        index += 1
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
            if not depth:
                break
        if char == "," and depth == 1:
            args.append("")
        else:
            args[-1] += char
    return [arg.strip() for arg in args], index


def _value(arg: str, names: Dict[str, int]) -> int:
    if arg.startswith("-"):
        return -_value(arg[1:], names)
    return ptmc_sources.c_int(arg, names)


def initializer(array: str) -> str:
    """Text between the braces of the initializer of ``array`` of ``programs.c``, comments removed.

    :raises ValueError: there is not exactly one such array.
    """
    text = _COMMENT.sub(" ", ptmc_sources.read_text(SOURCE))
    bodies = re.findall(r"\b" + re.escape(array) + r"\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;", text, flags=re.S)
    if len(bodies) != 1:
        raise ValueError(f"programs.c: expected one initialized array {array}, found {len(bodies)}")
    return bodies[0]


def calls(array: str) -> List[ptmc_macros.Call]:
    """Macro calls in the initializer of ``array`` of ``programs.c``.

    :raises ValueError: the initializer is not a comma separated list of ``PTM_xxx(...)`` calls.
    """
    body = initializer(array)
    names = _operand_names()
    found = []
    between = []
    index = 0
    while True:
        match = _CALL.search(body, index)
        if match is None:
            break
        between.append(body[index:match.start()])
        args, index = _arguments(body, match.end())
        found.append((match.group(1), tuple(_value(arg, names) for arg in args)))
    if not found:
        raise ValueError(f"programs.c: {array} holds no instruction macro")
    # nothing before the first call, one comma between two calls, at most one after the last
    expected = [""] + [","] * (len(found) - 1)
    after = body[index:].strip()
    if [text.strip() for text in between] != expected or after not in ("", ","):
        extra = next((text.strip() for text, wanted in zip(between, expected) if text.strip() != wanted), after)
        raise ValueError(f"programs.c: {array} holds {extra!r} next to its instruction macros")
    return found


def words(array: str) -> List[int]:
    """Instruction words of the program ``array`` of ``programs.c``."""
    return [ptmc_macros.model_word(macro, args) for macro, args in calls(array)]


# ---- the words the C compiler builds ------------------------------------------


def compiled_words(array: str, cc: str) -> List[int]:
    """Words of the program ``array``: its initializer as written, built by the C compiler ``cc``."""
    return ptmc_macros.compile_words(initializer(array), ptmc_sources.ptm_ins_h(), cc)


def _sha256(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def fingerprint(array: str) -> str:
    """SHA-256 of the initializer of ``array``, comments and the layout of white space left out."""
    return _sha256(" ".join(initializer(array).split()))


def header_fingerprint(text: str) -> str:
    """SHA-256 of every ``#define`` of a header: the macros and the operand names an initializer can use."""
    defines = [" ".join(line.split()) for line in ptmc_sources.logical_lines(text)
               if re.match(r"\s*#\s*define\b", line)]
    return _sha256("\n".join(defines))


def load_golden(path: str = GOLDEN) -> Dict[str, Any]:
    """Golden file as ``{"header": sha256, "programs": {"<array>": (sha256, words)}}``."""
    with open(path, encoding="utf-8") as stream:
        golden = json.load(stream)
    programs = {
        entry["array"]: (entry["fingerprint"], [int(word, 16) for word in entry["words"]])
        for entry in golden["programs"]
    }
    return {"header": golden["header_fingerprint"], "programs": programs}


def golden_words(golden: Dict[str, Any], array: str) -> List[int]:
    """Words the golden file holds for a program.

    :raises LookupError: the file has no such program, or was compiled from
        another text of its initializer or of ``ptm_ins.h``.
    """
    if array not in golden["programs"]:
        raise LookupError(f"{array} is not in the golden file; run tests/ptmc/regen_golden.py")
    recorded, words_ = golden["programs"][array]
    if recorded != fingerprint(array):
        raise LookupError(f"the initializer of {array} changed since the golden file was generated; "
                          "run tests/ptmc/regen_golden.py")
    if golden["header"] != header_fingerprint(ptmc_sources.read_text(ptmc_sources.ptm_ins_h())):
        raise LookupError("the definitions of ptm_ins.h changed since the golden file was generated; "
                          "run tests/ptmc/regen_golden.py")
    return words_


def write_golden(path: str, header_text: str, programs: Sequence[Tuple[str, Sequence[int]]]) -> None:
    """Write the golden file for ``(array, words)`` programs, one program per line."""
    rows = ",\n".join(
        "    " + json.dumps({
            "array": array, "fingerprint": fingerprint(array),
            "words": [f"{word:08X}" for word in words_],
        })
        for array, words_ in programs
    )
    text = (
        "{\n"
        '  "header": "components/ptm/ptm_ins.h",\n'
        f'  "header_fingerprint": {json.dumps(header_fingerprint(header_text))},\n'
        '  "programs": [\n' + rows + "\n  ]\n"
        "}\n"
    )
    with open(path, "w", encoding="utf-8", newline="\n") as stream:
        stream.write(text)


# ---- register values ----------------------------------------------------------


def _register(table: Dict[str, chip.BitField], fields: Dict[str, int]) -> int:
    value = 0
    for name, bits in fields.items():
        field = table[name.upper()]
        if not 0 <= bits < (1 << field.width):
            raise ValueError(f"{name} = {bits} does not fit its {field.width} bits")
        value |= bits << field.lo
    return value


def ccr(**fields: int) -> int:
    """Value of ``CCRx`` with the named fields, for example ``ccr(rep=255, end0=9)``."""
    return _register(chip.CCR, fields)


def icr(**fields: int) -> int:
    """Value of ``ICRx`` with the named fields, for example ``icr(ififo=1, iauto=1, irsh=1)``."""
    return _register(chip.ICR, fields)


def ocr(**fields: int) -> int:
    """Value of ``OCRx`` with the named fields."""
    return _register(chip.OCR, fields)


# ---- the camera of the DVP driver ---------------------------------------------
# D7..D0 are on CH0..CH7, the pixel clock on CH8, HSYNC on CH9 and VSYNC on CH10.

DVP_PCLK = 1 << 8
DVP_HSYNC = 1 << 9
DVP_VSYNC = 1 << 10

#: Ticks of one period of the pixel clock in :func:`dvp_pins`: low in the first half, high in the second.
DVP_PERIOD = 8


def d7_on_ch0(byte: int) -> int:
    """Levels of CH0..CH7 for a data byte: D7 on CH0 down to D0 on CH7."""
    return sum(((byte >> (7 - channel)) & 1) << channel for channel in range(8))


def dvp_slots(*frames: Sequence[int]) -> List[Tuple[int, int, int]]:
    """``(vsync, hsync, data)`` per period of the pixel clock for a camera that sends ``frames``.

    VSYNC is high for one period at first and for two periods after each
    frame; a frame is one line, HSYNC high over its bytes, with one blank
    period before and after it.
    """
    slots = [(1, 0, 0)]
    for frame in frames:
        slots.append((0, 0, 0))
        slots.extend((0, 1, byte) for byte in frame)
        slots.append((0, 0, 0))
        slots.extend([(1, 0, 0)] * 2)
    return slots


def dvp_pins(slots: Sequence[Tuple[int, int, int]]) -> Callable[[int], int]:
    """Pin levels per tick for ``slots``; the last slot lasts forever."""

    def pins(tick: int) -> int:
        vsync, hsync, byte = slots[min(tick // DVP_PERIOD, len(slots) - 1)]
        clock = DVP_PCLK if tick % DVP_PERIOD >= DVP_PERIOD // 2 else 0
        return d7_on_ch0(byte) | clock | (DVP_HSYNC if hsync else 0) | (DVP_VSYNC if vsync else 0)

    return pins
