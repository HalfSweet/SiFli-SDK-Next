"""Exercise GPTIM input capture and quadrature encoder modes in ARM firmware."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC = 0x20000000, 0x50000000
GPTIM1, GPTIM2 = 0x50090000, 0x500B0000
CR1, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, CCR1 = (
    0,
    12,
    16,
    20,
    24,
    28,
    32,
    36,
    40,
    44,
    52,
)
SMCR, ENCODER = 8, 3 << 16
TRIGGER = 1 << 6


class Timer:
    def __init__(self, owner, gate):
        self.owner = owner
        self.gate = gate
        self.reset()
        self.armed = []
        self.encoders = []
        self.bursts = iter((0, 65535, 3, 4))

    def reset(self):
        # The capture functions keep an unrelated trigger flag.
        self.regs = {CR1: 0, SMCR: 0, CCMR1: 0, CCMR2: 0, SR: TRIGGER}

    def capture(self, index, ticks):
        regs = self.regs
        flag = 2 << index
        self.owner.assertTrue(regs[CCER] & (1 << (index * 4)))
        if regs[SR] & flag:
            regs[SR] |= flag << 8
        regs[SR] |= flag
        regs[CCR1 + index * 4] = ticks

    def read(self, _cpu, offset, _size, _data):
        self.owner.assertTrue(self.owner.rcc[8] & self.gate)
        value = self.regs.get(offset, 0)
        if offset == CNT and self.regs.get(SMCR) == ENCODER:
            self.owner.assertTrue(self.regs[CR1] & 1)
            reverse = bool(self.regs[CCER] & 2)
            raw = value + (-1 if reverse else 1) * next(self.bursts)
            value = self.regs[CNT] = raw & 0xFFFF
            if value != raw:
                self.regs[SR] |= 1  # Update on overflow or underflow.
        if CCR1 <= offset <= CCR1 + 12:
            index = (offset - CCR1) // 4
            self.regs[SR] &= ~(2 << index)
            if index == 2 and value == 20:
                self.capture(index, 21)
        return value

    def write(self, _cpu, offset, _size, value, _data):
        self.owner.assertTrue(self.owner.rcc[8] & self.gate)
        regs = self.regs
        if offset == SR:
            value &= regs[SR]
            self.owner.assertTrue(value & TRIGGER)
        if offset == CNT and value < regs.get(CNT, 0):
            regs[SR] |= 1  # The simulated counter crosses ARR.
        if offset == EGR:
            if value & 1:
                regs[CNT] = 0
            for index in range(4):
                if value & (2 << index):
                    self.capture(index, regs[CNT])
        if offset in (CCMR1, CCMR2):
            self.owner.assertFalse(regs.get(CCER))
        regs[offset] = value
        if offset == CR1 and value & 1 and regs[SMCR] == ENCODER:
            self.owner.assertIn(regs[CCER], (0x11, 0x13))
            self.owner.assertEqual((regs[PSC], regs[ARR], regs[CNT]), (0, 65535, 0))
            self.owner.assertFalse(regs.get(DIER))
            self.owner.assertFalse(regs[CCMR2])
            self.encoders.append((regs[CCER], regs[CCMR1]))
        if offset == CCER and value:
            if value in (0x11, 0x13):
                self.owner.assertFalse(regs[CR1] & 1)
                return
            if (regs[CCMR1] | regs[CCMR2]) & 0xFFFF:
                self.owner.assertTrue(regs[CR1] & 1)
                self.owner.assertEqual(regs[SR], TRIGGER)
            self.armed.append(regs.copy())


class CaptureTest(unittest.TestCase):
    def read_clock(self, _cpu, offset, _size, _data):
        return self.rcc.get(offset, 0)

    def write_clock(self, _cpu, offset, _size, value, _data):
        if offset == 0x10:
            self.rcc[8] |= value
        elif offset == 0x18:
            self.rcc[8] &= ~value
        else:
            self.rcc[offset] = value
        if offset == 0:
            for timer in self.timers:
                if value & timer.gate:
                    self.assertTrue(self.rcc[8] & timer.gate)
                    timer.reset()

    @staticmethod
    def clear_enable(cpu, _access, address, _size, value, _data):
        iser = address - 0x80
        current = int.from_bytes(cpu.mem_read(iser, 4), "little")
        cpu.mem_write(iser, struct.pack("<I", current & ~value))

    def test_both_series(self):
        for family in ("sf32lb52", "sf32lb57"):
            with self.subTest(family=family):
                self.boot(family)

    def boot(self, family):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/capture/{family}/firmware"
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
        self.rcc = {0x24: 2 << 8, 8: 0x10}
        cpu.mmio_map(RCC, 4096, self.read_clock, None, self.write_clock, None)
        self.timers = first, second = Timer(self, 1 << 15), Timer(self, 1 << 16)
        cpu.mmio_map(GPTIM1, 4096, first.read, None, first.write, None)
        cpu.mmio_map(GPTIM2, 4096, second.read, None, second.write, None)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=2_000_000)
        self.assertEqual(int.from_bytes(cpu.mem_read(result["st_value"], 4), "little"), 0)
        self.assertEqual(self.rcc[8], 0x10)
        capture, restart, pwm = first.armed
        for regs in (capture, restart):
            self.assertEqual((regs[PSC], regs[ARR], regs[DIER]), (11, 9999, 1))
            self.assertEqual(regs[CCER], 0x1B31)
            self.assertEqual((regs[CCMR1] & 0xFFFF, regs[CCMR2] & 0xFFFF), (0x5501, 0xFD89))
        self.assertEqual((pwm[CCER], pwm[CCMR1] & 0xFFFF, pwm[CCMR2]), (0x100, 0, 0x680000))
        self.assertEqual(pwm[CCR1 + 8], 5000)
        (other,) = second.armed
        self.assertEqual((other[CCER], other[CCMR1], other[ARR]), (0x30, 0x100, 65535))
        self.assertEqual(other[PSC], 23 if family == "sf32lb52" else 47)
        self.assertEqual(first.encoders, [(0x11, 0x0101)])
        self.assertEqual(second.encoders, [(0x13, 0xF1F1)])
        self.assertEqual(first.regs[ARR], 999)
        for regs in (first.regs, second.regs):
            self.assertEqual(regs[SR], TRIGGER)
            self.assertFalse(regs[CR1] & 1 or regs[CCER] or regs.get(DIER))


if __name__ == "__main__":
    unittest.main()
