# SPDX-FileCopyrightText: 2026 HalfSweet
# SPDX-License-Identifier: Apache-2.0
"""Compile generated C against ``components/ptm/ptm.h`` on the host and print what it defines."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
from dataclasses import dataclass
from typing import Dict
from typing import List
from typing import Mapping
from typing import Optional
from typing import Sequence
from typing import Tuple

import ptmc_sources

CC_ENV = "PTMC_TEST_CC"

#: Flags the generated C has to compile with and give no warning.
CFLAGS = ("-std=c99", "-Wall", "-Wextra", "-Werror")

NO_CC = (f"no host C compiler: neither ${CC_ENV} nor `cc` is found on PATH, so the generated C is not "
         "compiled; the text of the generated files is still checked")


def find_cc() -> Optional[str]:
    """The host C compiler: ``$PTMC_TEST_CC``, else ``cc`` from ``PATH``; None when there is none."""
    given = os.environ.get(CC_ENV)
    return shutil.which(given) if given else shutil.which("cc")


def struct_members(type_name: str) -> List[str]:
    """Members of the struct ``type_name`` of ``ptm.h``, in order."""
    text = re.sub(r"/\*.*?\*/", "", ptmc_sources.read_text(ptmc_sources.DRIVER_H), flags=re.S)
    body = re.search(r"typedef\s+struct\s*\{(?P<body>[^}]*)\}\s*" + type_name + r"\s*;", text)
    if body is None:
        raise ValueError(f"ptm.h does not define {type_name}")
    return re.findall(r"\b\w+\s+(\w+)\s*;", body.group("body"))


def _main(unit: str, stem: str, regs: Sequence[str], channel: Optional[str]) -> str:
    """The test program for instance ``unit``, whose header names ``regs`` and, if given, ``channel``."""
    prefix = f"PTMP_{unit.upper()}"
    program = f"ptmp_{unit}"

    def members(member: str, type_name: str) -> List[str]:
        return [f'    printf("{member} {name} %u\\n", (unsigned){program}.{member}.{name});'
                for name in struct_members(type_name)]

    descriptor = [
        f'    printf("core %u\\n", (unsigned){program}.core);',
        f"    for (i = 0; i < {program}.words; i++)",
        f'        printf("word %lu\\n", (unsigned long){program}.code[i]);',
        *members("config", "sf_ptm_core_config_t"),
        *members("io", "sf_ptm_io_config_t"),
        f"    for (i = 0; i < {program}.ram_words; i++)",
        f'        printf("ram %lu\\n", (unsigned long){program}.ram_code[i]);',
        f"    for (i = 0; i < {program}.patch_count; i++)",
        f'        printf("patch %u %u %u\\n", {program}.patches[i].address, {program}.patches[i].high,',
        f"               {program}.patches[i].target);",
        f'    printf("buffer %d\\n", {program}.ram != NULL);',
    ]
    consts = [
        f'    printf("core %lu\\n", (unsigned long){prefix}_CORE);',
        f'    printf("core_any %d\\n", (int)({prefix}_CORE == SF_PTM_CORE_ANY));',
        f'    printf("words %lu\\n", (unsigned long){prefix}_TCM_WORDS);',
        *(f'    printf("enum {name} %d\\n", (int)SF_PTM_REG_{name});' for name in ("X", "Y", "A", "B")),
        *(f'    printf("reg {reg} %d\\n", (int){prefix}_REG_{reg.upper()});' for reg in regs),
        f"#ifdef {prefix}_OUT_CHANNELS",
        f'    printf("out %lu\\n", (unsigned long){prefix}_OUT_CHANNELS);',
        "#else",
        '    printf("out none\\n");',
        "#endif",
    ]
    unpack = ["    (void)argv;"]
    if channel is not None:
        window = f"{prefix}_{channel.upper()}"
        consts += [
            f"#ifdef {window}_WINDOW_SAMPLES",
            f'    printf("samples %lu\\n", (unsigned long){window}_WINDOW_SAMPLES);',
            f'    printf("mask %lu\\n", (unsigned long){window}_WINDOW_MASK);',
            f'    printf("bits %lu\\n", (unsigned long){window}_SAMPLE_BITS);',
            "#endif",
        ]
        unpack = [
            "    unsigned long word = strtoul(argv[2], NULL, 0);",
            "    unsigned long i;",
            f"    for (i = 0UL; i < {window}_WINDOW_SAMPLES; i++)",
            f'        printf("sample %lu\\n", (word >> {window}_SAMPLE_SHIFT(i))',
            f"               & ((1UL << {window}_SAMPLE_BITS) - 1UL));",
        ]
    return "\n".join([
        "#include <stdio.h>",
        "#include <stdlib.h>",
        "#include <string.h>",
        f'#include "{stem}.ptm.h"',
        "",
        "static void descriptor(void)", "{", "    unsigned i;", *descriptor, "}", "",
        "static void consts(void)", "{", *consts, "}", "",
        "static void unpack(char **argv)", "{", *unpack, "}", "",
        "int main(int argc, char **argv)",
        "{",
        "    if (argc < 2)",
        "        return 2;",
        '    if (strcmp(argv[1], "descriptor") == 0)',
        "        descriptor();",
        '    else if (strcmp(argv[1], "consts") == 0)',
        "        consts();",
        "    else",
        "        unpack(argv);",
        "    return 0;",
        "}",
        "",
    ])


class CompileError(AssertionError):
    """The host compiler refused the generated C, or warned about it."""


@dataclass(frozen=True)
class Descriptor:
    """The ``sf_ptm_program_t`` of a unit, as C reads it."""

    core: int
    words: Tuple[int, ...]
    #: Member -> value.
    config: Dict[str, int]
    io: Dict[str, int]
    ram: Tuple[int, ...]
    #: ``(address, high, target)``
    patches: Tuple[Tuple[int, int, int], ...]
    #: Whether the program has a buffer.
    buffer: bool


class Program:
    """The generated files of one unit, built with a test program."""

    def __init__(self, cc: str, files: Mapping[str, str], unit: str, stem: str, regs: Sequence[str] = (),
                 channel: Optional[str] = None) -> None:
        self._dir = tempfile.TemporaryDirectory(prefix="ptmc_host_c_")
        self.work = self._dir.name
        for name, text in {**files, "main.c": _main(unit, stem, regs, channel)}.items():
            with open(os.path.join(self.work, name), "w", encoding="utf-8", newline="\n") as stream:
                stream.write(text)
        self.exe = os.path.join(self.work, "program")
        command = [cc, *CFLAGS, "-I", self.work, "-I", ptmc_sources.ROOT, "-o", self.exe, "main.c", f"{stem}.ptm.c"]
        done = subprocess.run(command, cwd=self.work, capture_output=True, text=True)
        if done.returncode != 0 or done.stderr.strip():
            raise CompileError(f"{' '.join(command)}:\n{done.stderr}")

    def close(self) -> None:
        self._dir.cleanup()

    def run(self, *args: str) -> List[List[str]]:
        done = subprocess.run([self.exe, *args], capture_output=True, text=True, check=True)
        return [line.split() for line in done.stdout.splitlines()]

    def descriptor(self) -> Descriptor:
        rows = self.run("descriptor")

        def numbers(key: str) -> List[Tuple[int, ...]]:
            return [tuple(map(int, rest)) for what, *rest in rows if what == key]

        def members(key: str) -> Dict[str, int]:
            return {rest[0]: int(rest[1]) for what, *rest in rows if what == key}

        return Descriptor(numbers("core")[0][0], tuple(word for word, in numbers("word")), members("config"),
                          members("io"), tuple(word for word, in numbers("ram")), tuple(numbers("patch")),
                          numbers("buffer") == [(1,)])

    def consts(self) -> Dict[str, List[str]]:
        """What ``consts`` prints: the first word of each line -> the rest of the lines that start with it."""
        found: Dict[str, List[str]] = {}
        for key, *rest in self.run("consts"):
            found.setdefault(key, []).append(" ".join(rest))
        return found

    def unpack(self, word: int) -> List[int]:
        """The samples of FIFO word ``word``, taken apart with the constants of the header alone."""
        return [int(row[1]) for row in self.run("unpack", f"0x{word:08X}")]
