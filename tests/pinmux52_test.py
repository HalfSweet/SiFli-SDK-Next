"""Exercise static and dynamic PINR selection in the boardless SF52 image."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM = 0x20000000
PA00 = 0x50003034
PINR = 0x5000B048
PE, PS = 0x500CB06C, 0x500CB070
PBR0 = 0x500CB05C
SEED = 0xA5A59A85


class Pinmux52Test(unittest.TestCase):
    def boot(self, pad):
        key = f"{os.environ['TEST_WORKSPACE']}/examples/pinmux52/firmware"
        files = runfiles.Create()
        firmware = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            self.assertIsNone(symbols.get_symbol_by_name("sf_pin_group_runtime"))
            entry, data, status = (
                symbols.get_symbol_by_name(name)[0]["st_value"]
                for name in ("sf_entry", "data_pad", "route_status")
            )

        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        for base in (0x50000000, 0x50003000, 0x5000B000, 0x500CB000, 0xE000E000):
            cpu.mem_map(base, 4096)

        def put(addr, value):
            cpu.mem_write(addr, struct.pack("<I", value))

        def get(addr):
            return int.from_bytes(cpu.mem_read(addr, 4), "little")

        cpu.mem_write(RAM, firmware)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, entry & ~1, count=100_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), entry & ~1)
        for addr in (PA00 + 41 * 4, PA00 + 42 * 4, PA00 + 36 * 4, PBR0, PE, PS, PINR):
            put(addr, SEED)
        put(data, pad)
        writes = []
        cpu.hook_add(
            UC_HOOK_MEM_WRITE,
            lambda *args: writes.append(args[2]),
            begin=0x50000000,
            end=0x500CBFFF,
        )
        cpu.emu_start(entry | 1, 0, count=100_000)
        return get(status), get, writes

    def test_two_fields_in_one_pinr_and_independent_wake_bits(self):
        for pad in (42, 36):
            with self.subTest(sda=pad):
                result, get, writes = self.boot(pad)
                self.assertEqual(result, 0)
                self.assertEqual(writes.count(PINR), 2)
                self.assertEqual(get(PINR), (SEED & ~0x3F3F) | (pad << 8) | 41)
                self.assertEqual(get(PA00 + 41 * 4), (SEED & ~0x7F) | 0x74)
                self.assertEqual(get(PA00 + pad * 4), (SEED & ~0x7F) | 0x74)
                for reg in PE, PS:
                    self.assertEqual(get(reg), SEED | (1 << 13) | (1 << (pad - 28)))

    def test_backup_and_disconnected_wake_pads(self):
        for pad in (24, 28):
            with self.subTest(sda=pad):
                result, get, writes = self.boot(pad)
                self.assertEqual(result, 0)
                self.assertEqual(get(PBR0), SEED | 0x18 if pad == 24 else SEED)
                self.assertEqual(writes.count(PBR0), int(pad == 24))
                for reg in PE, PS:
                    self.assertEqual(writes.count(reg), 1)
                    self.assertEqual(get(reg), SEED | (1 << 13))

    def test_rejects_collisions_and_invalid_runtime_routes_before_io(self):
        for pad in (41, 45, 160, 0xFFFFFFFF):
            with self.subTest(sda=pad):
                result, _, writes = self.boot(pad)
                self.assertEqual(result, 1)
                self.assertEqual(writes, [])


if __name__ == "__main__":
    unittest.main()
