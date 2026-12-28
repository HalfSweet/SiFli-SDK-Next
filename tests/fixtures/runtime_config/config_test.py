"""Compare each application's native headers with the storage its libraries allocate."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles


def constant(elf, table, name):
    value = table.get_symbol_by_name(name)[0]
    section = elf.get_section(value["st_shndx"])
    offset = value["st_value"] - section["sh_addr"]
    return struct.unpack_from("<I", section.data(), offset)[0]


class RuntimeConfigTest(unittest.TestCase):
    def test_selected_headers(self):
        files = runfiles.Create()
        base = f"{os.environ['TEST_WORKSPACE']}/tests/fixtures/runtime_config/firmware"
        for image, stack, expected, local in (
            ("free_default", "uxIdleTaskStack", 192 * 4, 64),
            ("free_custom", "uxIdleTaskStack", 256 * 4, 128),
            ("rtx_default", "os_idle_thread_stack", 512, 64),
            ("rtx_custom", "os_idle_thread_stack", 1536, 64),
        ):
            path = Path(files.Rlocation(f"{base}_{image}.elf"))
            with self.subTest(image=image), path.open("rb") as stream:
                elf = ELFFile(stream)
                table = elf.get_section_by_name(".symtab")
                self.assertEqual(constant(elf, table, "app_idle_bytes"), expected)
                # GCC appends a suffix to the static array. Clang prefixes its function.
                sizes = [s["st_size"] for s in table.iter_symbols() if stack in s.name.split(".")]
                self.assertEqual(sizes, [expected])
                self.assertEqual(constant(elf, table, "app_local_bytes"), local)
                self.assertEqual(table.get_symbol_by_name("local_pool")[0]["st_size"], local)


if __name__ == "__main__":
    unittest.main()
