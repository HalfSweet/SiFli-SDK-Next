# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Read-back check: what the generated C loads into a core, read from its text, against the image.

This check compares the image with the text of ``<stem>.ptm.c`` and the
constants of ``<stem>.ptm.h`` it uses.  It reads the text the way a
compiler of C would take it, for the lines the program is made of, and
does not import :mod:`ptmc.artifacts`, which writes them:

* ``s_code``: the instruction words of the TCM, one ``0x........U`` per line,
  as many as its size constant says, and the words of the image;
* ``s_ram_code`` and ``s_ram``, for a proc in RAM: the words of the buffer
  and the size of the buffer;
* ``s_patches``: the word of ``s_code``, the half and the word of the buffer
  of every entry, against ``Image.patches``;
* the initializer of ``ptmp_<unit>``: every member of ``sf_ptm_program_t``
  that the program needs once, each with the array or the size constant that
  belongs to it, and no RAM member for a proc in the TCM;
* its ``config`` and ``io``: every member of ``sf_ptm_core_config_t`` and
  ``sf_ptm_io_config_t`` once, each the field of ``CCR``, ``ICR`` or ``OCR``
  that ``components/ptm/ptm.c`` writes it to, with the value of the image.

The comments, the listing and the rest of the header are not read: their
text is for people, and the host tests of the generated files keep it.  A
difference raises :class:`~ptmc.diag.TranslationError` with the check
``readback``.
"""

from __future__ import annotations

import re
from typing import Any
from typing import Dict
from typing import List
from typing import Optional
from typing import Tuple

from ..diag import TranslationError

#: Member of ``sf_ptm_core_config_t`` -> the field of ``CCR`` it is written to.
CORE_FIELDS: Dict[str, str] = {"psc": "PSC", "rep": "REP", "end0": "END0", "end1": "END1"}
#: Member of ``sf_ptm_io_config_t`` -> the field of ``ICR`` or ``OCR`` it is written to.
IO_FIELDS: Dict[str, str] = {
    "ififo_en": "IFIFO", "iauto": "IAUTO", "ibase": "IBASE", "irsh": "IRSH", "iblock": "IBLOCK",
    "ishift": "ISHIFT", "ilimit": "ILIMIT",
    "ofifo_en": "OFIFO", "oauto": "OAUTO", "obase": "OBASE", "orsh": "ORSH", "oblock": "OBLOCK",
    "oshift": "OSHIFT", "olimit": "OLIMIT",
}

_DEFINE = re.compile(r"#define (\w+) +(\d+U|SF_PTM_CORE_ANY)(?= )")
#: ``SF_PTM_CORE_ANY`` of ``components/ptm/ptm.h``.
_CORE_ANY = 0xFF
_WORD = re.compile(r" {4}0x([0-9A-Fa-f]{8})U,(?: /\*.*\*/)?")
_FIELD = re.compile(r" {8}\.(\w+) *= (\d+)U,")
_PATCH = re.compile(r" {4}\{(\d+)U, ([01])U, (\d+)U\},")
_POINTER = re.compile(r" {4}\.(\w+) = (s_\w+),")
_COUNT = re.compile(r" {4}\.(\w+) = (PTMP_\w+),")
_PROGRAM = r"const sf_ptm_program_t ptmp_\w+ = \{"
_PATCH_COUNT = "    .patch_count = sizeof(s_patches) / sizeof(s_patches[0]),"


def _fail(item: str, where: str, expected: object, actual: object) -> TranslationError:
    return TranslationError("readback", item, where, expected, actual)


class _Text:
    def __init__(self, text: str, file: str, constants: Dict[str, int]) -> None:
        self.lines = text.split("\n")
        self.file = file
        self.constants = constants

    def where(self, index: int) -> str:
        return f"line {index + 1} of {self.file}"

    def find(self, pattern: str) -> Optional[Tuple[int, re.Match]]:
        """The one line that matches ``pattern`` whole, None when none does."""
        found = [(index, match) for index, match in ((index, re.fullmatch(pattern, line))
                                                    for index, line in enumerate(self.lines)) if match]
        if len(found) > 1:
            raise _fail("text", self.where(found[1][0]), f"one line `{pattern}`", "two")
        return found[0] if found else None

    def size(self, name: str, index: int) -> int:
        if name not in self.constants:
            raise _fail("size", self.where(index), "a constant of the header", name)
        return self.constants[name]

    def body(self, opening: str, closing: str, what: str) -> Tuple[int, List[Tuple[int, str]]]:
        """The line ``opening`` and the lines after it, by their index, up to ``closing``."""
        found = self.find(opening)
        if found is None:
            raise _fail(what, self.file, f"a line `{opening}`", "none")
        rows = []
        for index in range(found[0] + 1, len(self.lines)):
            if self.lines[index] == closing:
                return found[0], rows
            rows.append((index, self.lines[index]))
        raise _fail(what, self.where(found[0]), f"a line `{closing}` after it", "none")

    def rows(self, opening: str, closing: str, pattern: "re.Pattern[str]", what: str) -> Tuple[int, List[re.Match]]:
        """The lines of :meth:`body`, each matched by ``pattern``."""
        start, lines = self.body(opening, closing, what)
        matches = []
        for index, line in lines:
            match = pattern.fullmatch(line)
            if match is None:
                raise _fail(what, self.where(index), "an initializer", line)
            matches.append(match)
        return start, matches

    def words(self, array: str, what: str) -> Tuple[int, List[int]]:
        """The size constant of ``array`` and its words."""
        opening = rf"static const uint32_t {array}\[(\w+)\] = \{{"
        index, rows = self.rows(opening, "};", _WORD, what)
        name = re.fullmatch(opening, self.lines[index]).group(1)
        words = [int(row.group(1), 16) for row in rows]
        if self.size(name, index) != len(words):
            raise _fail(what, self.where(index), f"{name} = {len(words)}, the words written", self.size(name, index))
        return self.size(name, index), words

    def fields(self, member: str, table: Dict[str, str], what: str) -> Dict[str, int]:
        """The field of each member of the initializer ``.member = { ... }``, by the name of the field."""
        index, rows = self.rows(rf" {{4}}\.{member} = \{{", "    },", _FIELD, what)
        values: Dict[str, int] = {}
        for row in rows:
            name, value = row.group(1), int(row.group(2))
            if name not in table or table[name] in values:
                raise _fail(what, self.where(index), f"each member of .{member} once", f".{name}")
            values[table[name]] = value
        if len(values) != len(table):
            missing = sorted(name for name, field in table.items() if field not in values)
            raise _fail(what, self.where(index), f"every member of .{member}", f"none for {missing}")
        return values

    def program(self) -> Tuple[Dict[str, str], Dict[str, int]]:
        """The arrays and the sizes ``ptmp_<unit>`` names, by member; the blocks of :meth:`fields` left out."""
        _start, lines = self.body(_PROGRAM, "};", "program")
        arrays: Dict[str, str] = {}
        sizes: Dict[str, int] = {}
        nested = False
        for index, line in lines:
            if nested or line in ("    .config = {", "    .io = {"):
                nested = line != "    },"
                continue
            pointer, count = _POINTER.fullmatch(line), _COUNT.fullmatch(line)
            if pointer is not None and pointer.group(1) not in arrays:
                arrays[pointer.group(1)] = pointer.group(2)
            elif count is not None and count.group(1) not in sizes:
                sizes[count.group(1)] = self.size(count.group(2), index)
            elif line == _PATCH_COUNT and "patch_count" not in sizes:
                sizes["patch_count"] = 0
            else:
                raise _fail("program", self.where(index), "a member of sf_ptm_program_t, once", line.strip())
        return arrays, sizes


def check(source: str, header: str, image: Any, stem: str) -> None:
    """Read the program of ``image`` back from ``source``, the text of ``<stem>.ptm.c``, and ``header``.

    :raises TranslationError: the text loads something else than the image
    """
    constants = {match.group(1): _CORE_ANY if match.group(2) == "SF_PTM_CORE_ANY" else int(match.group(2)[:-1])
                 for match in map(_DEFINE.match, header.split("\n")) if match}
    text = _Text(source, f"{stem}.ptm.c", constants)
    tcm_size, tcm = text.words("s_code", "words")
    if tuple(tcm) != tuple(image.words):
        address = next((n for n, (one, other) in enumerate(zip(tcm, image.words)) if one != other), len(tcm))
        raise _fail("words", f"address {address} of s_code", [hex(word) for word in image.words[address:address + 1]],
                    [hex(word) for word in tcm[address:address + 1]] or "no word")
    arrays, sizes = text.program()
    wanted_arrays = {"code": "s_code"}
    wanted_sizes = {"core": _CORE_ANY if image.core is None else image.core, "words": tcm_size}
    if image.ram:
        wanted_arrays.update(ram="s_ram", ram_code="s_ram_code", patches="s_patches")
        wanted_sizes.update(ram_words=len(image.ram), patch_count=0)
    if (arrays, sizes) != (wanted_arrays, wanted_sizes):
        raise _fail("program", text.file, (wanted_arrays, wanted_sizes), (arrays, sizes))
    if image.ram:
        _ram_size, ram = text.words("s_ram_code", "ram")
        if tuple(ram) != tuple(image.ram):
            address = next((n for n, (one, other) in enumerate(zip(ram, image.ram)) if one != other), len(ram))
            raise _fail("ram", f"word {address} of s_ram_code", [hex(word) for word in image.ram[address:address + 1]],
                        [hex(word) for word in ram[address:address + 1]] or "no word")
        buffer = text.find(r"static uint32_t s_ram\[(\w+)\];")
        if buffer is None or text.size(buffer[1].group(1), buffer[0]) != len(image.ram):
            raise _fail("ram", text.file, f"a buffer s_ram of {len(image.ram)} words", buffer and buffer[1].group(0))
        _start, rows = text.rows(r"static const sf_ptm_patch_t s_patches\[\] = \{", "};", _PATCH, "patches")
        patches = sorted((int(row.group(1)), row.group(2) == "1", int(row.group(3))) for row in rows)
        wanted = sorted((patch.address, patch.high, patch.target) for patch in image.patches)
        if patches != wanted:
            raise _fail("patches", text.file, f"(word, upper half, word of the buffer) {wanted}", patches)
    elif text.find(r"static uint32_t s_ram\[(\w+)\];") is not None:
        raise _fail("ram", text.file, "no buffer for a proc in the TCM", "s_ram")
    config = image.config
    core = text.fields("config", CORE_FIELDS, "ccr")
    if core != dict(config.ccr):
        raise _fail("ccr", ".config", dict(config.ccr), core)
    io = text.fields("io", IO_FIELDS, "icr/ocr")
    if io != {**config.icr, **config.ocr}:
        raise _fail("icr/ocr", ".io", {**config.icr, **config.ocr}, io)
