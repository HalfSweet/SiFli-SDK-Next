"""Exercise single-shot GPADC and TSEN conversions in the linked ARM firmware."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, CFG, TSEN = 0x20000000, 0x50000000, 0x5000B000, 0x50089000
SYSTICK = 0xE000E010
ADC_GATE, TSEN_GATE = 1 << 22, 1 << 23


class AnalogTest(unittest.TestCase):
    def get(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def set(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value))

    def reset(self):
        self.adc.clear()
        self.resets += 1

    def read_register(self, _cpu, offset, size, regs):
        self.assertEqual(size, 4)
        if regs is self.adc and offset == self.adc_irq and self.pending:
            # Complete on a delayed poll. The timeout path receives no flag.
            self.pending -= 1
            if not self.pending:
                regs[offset] |= 4
        return regs.get(offset, 0)

    def write_register(self, _cpu, offset, size, value, regs):
        self.assertEqual(size, 4)
        if regs is self.rcc:
            if offset == 0x14:
                regs[12] |= value
            elif offset == 0x1C:
                regs[12] &= ~value
            elif offset == 4 and value & ADC_GATE:
                self.reset()
        if regs is self.adc:
            rising = value & ~regs.get(offset, 0)
            if offset == 0 and rising & (1 << (21 if self.lb57 else 19)):
                self.ldo_tick = self.ticks
            if offset == self.ctrl and rising & (1 << (12 if self.lb57 else 11)):
                self.assertGreaterEqual(self.ticks - self.ldo_tick, 2, "reference not settled")
                self.core_tick = self.ticks
            if offset == self.adc_irq:
                value = (value & 2) | (0 if value & 1 else regs.get(offset, 0) & 4)
            elif offset == self.ctrl and value & 2:
                self.sample(value)
                value &= ~2
        if regs is self.tsen:
            if offset == 8:
                value = (value & 2) | (regs[offset] & 4 & ~(value << 2))
            elif offset == 0 and value & 4:
                self.measure(value)
        regs[offset] = value

    def sample(self, control):
        self.assertGreaterEqual(self.ticks - self.core_tick, 2, "core not settled")
        self.assertTrue(self.rcc[12] & ADC_GATE)
        self.assertEqual(self.adc[self.adc_irq], 2)  # Masked and no stale completion.
        self.assertTrue(control & (1 << (12 if self.lb57 else 11)))
        self.assertFalse(control & (7 << (8 if self.lb57 else 7)), "DMA or a trigger is on")
        self.assertEqual((control >> (4 if self.lb57 else 3)) & 15, 8)
        bias = self.adc[0]
        self.assertTrue(bias & (1 << (21 if self.lb57 else 19)))
        self.assertTrue(bias & 128)
        self.assertFalse(bias & 256)
        if self.lb57:
            self.assertEqual(self.adc[4], 3)  # LDO switch plus inherited VBAT divider.
            self.assertTrue(control & (1 << 29))
            self.assertFalse(control & (1 << 25))
            self.assertEqual((control >> 18) & 15, 3)
            self.assertEqual(self.adc[self.ctrl + 4], (100 << 24) | 95)
        else:
            # PCLK1 is 24 MHz on the fixture, 48 MHz on the Nano example.
            conv, sample, delay = (100, 95, 3) if self.demo else (50, 47, 1)
            self.assertEqual((control >> 17) & 15, delay)
            self.assertEqual(self.adc[self.ctrl + 4], (conv << 24) | sample)
        inputs = []
        for i in range(self.slots):
            slot = self.adc[self.slot0 + 4 * i]
            if slot & 1:
                self.assertEqual(i, len(inputs))
                channel = (slot >> 8) & (15 if self.lb57 else 7)
                inputs.append(channel)
                result = self.results + 4 * (i // 2)
                if i % 2 == 0:
                    self.adc[result] = 0
                # Bits 15..12 are reserved on 52 and valid slot bits on 57.
                self.adc[result] |= (0xA234 + channel) << (16 * (i % 2))
        expected = self.inherited | 1 | (2 if self.slots - 1 in inputs else 0)
        self.assertEqual(self.get(self.anau), expected)
        self.scans.append(inputs)
        self.assertEqual(bool(bias & 64), len(self.scans) == 4)
        self.pending = 0 if len(self.scans) == 2 else 2

    def measure(self, control):
        self.assertTrue(self.rcc[12] & TSEN_GATE)
        self.assertEqual(self.get(self.anau), self.inherited | 1)
        self.assertEqual(control & 0x807, 0x807)
        self.assertEqual(control >> 12, 48 if self.demo else 24)
        self.assertEqual(self.tsen[8], 2)  # Masked and no stale completion.
        self.measurements += 1
        if self.measurements != 2:
            self.tsen[4] = 0xF000 | (1073 if self.measurements == 1 else 650)
            self.tsen[8] |= 4

    def boot(self, lb57, demo=False):
        self.lb57, self.demo = lb57, demo
        self.slots = 12 if lb57 else 8
        self.slot0 = 8 if lb57 else 4
        self.ctrl = 0x54 if lb57 else 0x38
        self.adc_irq = self.ctrl + 12
        self.results = self.slot0 + 4 * self.slots
        self.anau = CFG + (0x44 if lb57 else 0x88)
        self.inherited = 0x11 if lb57 else 0x10
        self.resets = self.measurements = self.pending = 0
        self.scans = []
        family = "sf32lb57" if lb57 else "sf32lb52"
        product = "examples/nano_analog" if demo else f"tests/analog/{family}"
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/{product}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            symbols = {
                s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
            }
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(vectors, image)
        cpu.mem_map(0xE000E000, 4096)
        cpu.mem_map(CFG, 4096)
        self.set(self.anau, self.inherited)
        self.rcc = {0x24: 0 if demo else 1 << 8, 12: 0x10}
        initial = {
            0: 0x100 | (1 << (17 if lb57 else 15)),
            # The reset values of the chips. On 57 the filter is on as well.
            self.ctrl: 0x43100060 if lb57 else 0x803B0,
            self.ctrl + 4: 0x3000008,
            self.results - 4: 0x401,
        }
        if lb57:
            initial[4] = 2
        self.adc = {**initial, self.adc_irq: 4}
        self.tsen = {0: 0x2A, 8: 4}
        blocks = [(RCC, self.rcc), (0x500B2000 if lb57 else 0x50087000, self.adc)]
        if not lb57:
            blocks.append((TSEN, self.tsen))
        for base, regs in blocks:
            cpu.mmio_map(base, 4096, self.read_register, regs, self.write_register, regs)

        self.ticks = 0

        def tick(*_):
            self.ticks += 1
            self.set(SYSTICK, 5 | (1 << 16))

        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=SYSTICK, end=SYSTICK)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=2_000_000)
        self.assertEqual(self.get(symbols["sf_exit_status"]), 0)
        self.assertEqual(self.get(self.anau), self.inherited)
        self.assertEqual(self.rcc[12], 0x10)
        for offset, value in initial.items():
            self.assertEqual(self.adc[offset], value, hex(offset))
        self.assertEqual(self.adc[self.adc_irq], 0)
        if not lb57:
            self.assertEqual((self.tsen[0], self.tsen[8]), (0x2A, 0))
        self.assertEqual(self.measurements, 0 if lb57 else 1 if demo else 3)
        self.assertEqual(self.resets, 0 if demo else 1)
        if demo:
            self.assertEqual(self.scans, [[7]])
            self.assertEqual(self.get(symbols["die_millicelsius"]), 25047)
            self.assertEqual(self.get(symbols["vbat_raw"]) & 65535, 0x23B)
        else:
            self.assertEqual(
                self.scans, [list(range(self.slots)), [0], [2, 6, 2], [self.slots - 1]]
            )

    def test_dual_family(self):
        for lb57 in (False, True):
            with self.subTest(lb57=lb57):
                self.boot(lb57)

    def test_nano_analog(self):
        self.boot(False, demo=True)


if __name__ == "__main__":
    unittest.main()
