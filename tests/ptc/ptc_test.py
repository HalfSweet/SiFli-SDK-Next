"""Run SF32LB52 BTIM1 and PTC1 firmware with a modeled hardware event path."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, PTC, BTIM = 0x20000000, 0x50000000, 0x50080000, 0x50092000
GATE, TIMER_GATE = 1 << 31, 1 << 17
MEM = 0xD0


class PtcTest(unittest.TestCase):
    def read_rcc(self, _, offset, size, ctx):
        return self.gates if offset == 8 else 0

    def write_rcc(self, _, offset, size, value, ctx):
        if offset == 0:
            self.assertIn(value, (0, TIMER_GATE, GATE))
            self.assertEqual(self.gates & value, value)
            if value == GATE:
                self.regs = {}
            return
        self.assertIn(value, (TIMER_GATE, GATE))
        self.assertIn(offset, (0x10, 0x18))
        if offset == 0x10:
            self.gates |= value
        else:
            self.assertFalse(any(self.regs.get(i * 16) for i in range(1, 5)) and value == GATE)
            self.gates &= ~value

    def read_ptc(self, _, offset, size, ctx):
        self.assertTrue(self.gates & GATE)
        return self.regs.get(offset, 0)

    def write_ptc(self, _, offset, size, value, ctx):
        self.assertTrue(self.gates & GATE)
        self.assertEqual(size, 4)
        if offset == 4:  # W1C, no global transfer-error acknowledgement
            self.assertIn(value, (1, 2, 4, 8))
            self.regs[0] = self.regs.get(0, 0) & ~value
            return
        if offset >= MEM:
            self.assertIn(offset, range(MEM, MEM + 16, 4))
            self.assertFalse(self.regs.get(16 + 4 * (offset - MEM)))
            self.assertEqual(value, 0)
        else:
            self.assertIn(offset // 16, range(1, 5))
            base = offset & ~15
            target = PTC + MEM + (base - 16) // 4
            if offset == base and value:
                self.assertEqual(value >> 8, 7 << 8)  # ADD, positive polarity, no repeat
                self.assertEqual(self.regs[base + 4], target)
                self.assertEqual(self.regs[base + 8], 1)
                self.assertEqual(self.regs[target - PTC], 0)
                self.arms.append(value & 255)
            elif offset != base:
                self.assertFalse(self.regs.get(base))
                self.assertIn(offset - base, (4, 8))
                self.assertIn(value, (0, target if offset - base == 4 else 1))
        self.regs[offset] = value

    def event(self, selector):
        for index in range(4):
            base = 16 + 16 * index
            if self.regs.get(base, 0) & 255 == selector:
                target = self.regs[base + 4] - PTC
                self.regs[target] = (self.regs[target] + self.regs[base + 8]) & 0xFFFFFFFF
                self.regs[0] = self.regs.get(0, 0) | 1 << index

    def stimulus(self, cpu, access, address, size, value, kind):
        if kind == "timer" and value & 1:
            self.assertTrue(self.gates & TIMER_GATE)
            for _ in range(3):
                self.event(14)
        elif kind == "scenario":
            if value == 1:
                self.regs[MEM] = 0xFFFFFFFF
            if value == 2:
                self.regs[0] |= 1 << 16
        elif kind == "trigger" and value:
            self.event(value)

    def test_ptc1(self):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/ptc/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            symbols = {
                s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
            }
        for initial in (0x100, 0x100 | GATE):
            with self.subTest(gates=initial):
                self.regs = {0: 1 << 23, 16: 1}  # A reset clears an error and a task.
                self.gates, self.arms = initial, []
                cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
                cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
                cpu.mem_map(RAM, 0x80000)
                cpu.mem_write(vectors, image)
                cpu.mem_map(0xE000E000, 4096)
                cpu.mem_map(BTIM, 4096)
                cpu.mmio_map(RCC, 4096, self.read_rcc, None, self.write_rcc, None)
                cpu.mmio_map(PTC, 4096, self.read_ptc, None, self.write_ptc, None)
                for addr, kind in (
                    (BTIM, "timer"),
                    (symbols["ptc_scenario"], "scenario"),
                    (symbols["ptc_trigger"], "trigger"),
                ):
                    cpu.hook_add(UC_HOOK_MEM_WRITE, self.stimulus, kind, begin=addr, end=addr)
                sp, pc = struct.unpack_from("<II", image)
                cpu.reg_write(UC_ARM_REG_SP, sp)
                cpu.emu_start(pc, 0, timeout=5_000_000, count=1_000_000)
                status = int.from_bytes(cpu.mem_read(symbols["sf_exit_status"], 4), "little")
                self.assertEqual(status, 0, "failure at line in main.c")
                self.assertEqual(self.gates, 0x100)
                self.assertFalse(any(self.regs.values()))
                self.assertEqual(
                    self.arms, [14, 10, 2, 4, 5, 6, 7, 8, 10, 14, 15, 16, 18, 19, 20, 21, 21, 21]
                )
                self.assertEqual(cpu.mem_read(0xE000E100, 0x300), bytes(0x300))


if __name__ == "__main__":
    unittest.main()
