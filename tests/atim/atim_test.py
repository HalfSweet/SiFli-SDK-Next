"""Run advanced timer firmware against primary-output and update-event models."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC = 0x20000000, 0x50000000
ATIM1, ATIM2 = 0x50004000, 0x50005000
CR1, DIER, SR, EGR, CCER, CNT, PSC, ARR, RCR, BDTR = 0, 12, 16, 20, 32, 36, 40, 44, 48, 68
MOE, BIF = 1 << 15, 1 << 7


class Timer:
    def __init__(self, owner, gate):
        self.owner = owner
        self.gate = gate
        self.regs = {}
        self.starts = []

    def read(self, _cpu, offset, _size, _data):
        self.owner.assertTrue(self.owner.rcc[12] & self.gate)
        return self.regs.get(offset, 0)

    def write(self, _cpu, offset, _size, value, _data):
        self.owner.assertTrue(self.owner.rcc[12] & self.gate)
        regs = self.regs
        if offset == SR:
            value &= regs.get(SR, 0)  # Write zero to clear.
        if offset == EGR:
            if value & 1:
                regs[CNT] = 0
                regs[SR] = regs.get(SR, 0) | 1
            if value & BIF:
                regs[SR] |= BIF
                regs[BDTR] &= ~MOE
        if offset == CCER:
            # No inverted or complementary output may be armed, even transiently.
            self.owner.assertEqual(value & ~0x1111, 0)
        if offset == BDTR:
            self.owner.assertIn(value, (0, MOE))
            if value:
                self.owner.assertTrue(regs.get(CCER, 0))
                self.owner.assertFalse(regs.get(SR, 0) & BIF)
        regs[offset] = value
        if offset == CR1 and value & 1:
            self.owner.assertFalse(regs[SR] & 1)
            self.starts.append(regs.copy())
            if value & 8:
                regs[CR1] &= ~1
                regs[SR] |= 1
            else:
                regs[CNT] = 0x80000123


class AtimTest(unittest.TestCase):
    def read_clock(self, _cpu, offset, _size, _data):
        return self.rcc.get(offset, 0)

    def write_clock(self, _cpu, offset, _size, value, _data):
        if offset == 0x14:
            self.rcc[12] |= value
        elif offset == 0x1C:
            self.rcc[12] &= ~value
        else:
            self.rcc[offset] = value
        if offset == 4:
            for timer in self.timers:
                if value & timer.gate:
                    self.assertTrue(self.rcc[12] & timer.gate)
                    timer.regs.clear()

    @staticmethod
    def clear_enable(cpu, _access, address, _size, value, _data):
        iser = address - 0x80
        current = int.from_bytes(cpu.mem_read(iser, 4), "little")
        cpu.mem_write(iser, struct.pack("<I", current & ~value))

    def test_both_series(self):
        for family in ("sf32lb52", "sf32lb57"):
            with self.subTest(family=family):
                self.boot(family)

    def check_shots(self, shots):
        self.assertEqual(len(shots), 3)
        for regs in shots:
            self.assertEqual((regs[PSC], regs[ARR], regs[RCR]), (23, 74999, 9))
            self.assertEqual((regs[CR1], regs[DIER]), (0x8D, 1))
            self.assertFalse(regs.get(CCER) or regs.get(BDTR))

    def boot(self, family):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/atim/{family}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            result = elf.get_section_by_name(".symtab").get_symbol_by_name("sf_exit_status")[0]
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(vectors, image)
        cpu.mem_map(0xE000E000, 4096)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.clear_enable, begin=0xE000E180, end=0xE000E19F)
        self.rcc = {0x24: 2 << 8, 12: 0x10}  # PCLK1 = 12 MHz.
        cpu.mmio_map(RCC, 4096, self.read_clock, None, self.write_clock, None)
        first = Timer(self, 1 << 9)
        self.timers = [first]
        cpu.mmio_map(ATIM1, 4096, first.read, None, first.write, None)
        if family == "sf32lb57":
            second = Timer(self, 1 << 10)
            self.timers.append(second)
            cpu.mmio_map(ATIM2, 4096, second.read, None, second.write, None)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=2_000_000)
        self.assertEqual(int.from_bytes(cpu.mem_read(result["st_value"], 4), "little"), 0)
        self.assertEqual(self.rcc[12], 0x10)
        self.assertEqual(len(first.starts), 6)
        pwm, restart, *shots, broken = first.starts
        self.assertEqual((pwm[PSC], pwm[ARR], pwm[RCR]), (11, 0xFFFFFFFE, 2))
        self.assertEqual((pwm[CR1], pwm[CCER], pwm[BDTR]), (0x85, 0x1111, MOE))
        self.assertEqual((pwm[24], pwm[28]), (0x68680000, 0x68680000))
        self.assertEqual([pwm[reg] for reg in (52, 56, 60, 64)], [0, 1 << 31, 0xFFFFFFFF, 100000])
        self.assertEqual((restart[56], restart[CCER]), (80000, 0x1110))
        self.check_shots(shots)
        self.assertEqual((broken[ARR], broken[CCER], broken[52]), (999, 1, 250))
        self.assertFalse(first.regs[SR] & BIF)
        self.assertFalse(first.regs[CR1] & 1 or first.regs[CCER] or first.regs[BDTR])
        if family == "sf32lb57":
            self.check_shots(second.starts)
            self.assertFalse(second.regs[CR1] & 1 or second.regs[CCER] or second.regs[BDTR])


if __name__ == "__main__":
    unittest.main()
