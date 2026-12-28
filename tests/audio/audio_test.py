"""Execute both HCPU audio drivers and the complete SF32LB57-LCD microphone example."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, PADS = 0x20000000, 0x50000000, 0x50003000
PDM1, PDM2, I2S1, I2S2 = 0x5009A000, 0x5009B000, 0x50009000, 0x5008A000
I2C1, SYSTICK, MIC_PADS = 0x5009C000, 0xE000E010, PADS + 0x68 + 55 * 4
PDM_PWREN = 1 << 4
INITIAL_PADS = struct.pack("<II", 2, 1)
INITIAL_AW = {2: 0x41, 4: 0x9B, 0x12: 0x8A, 0x10: 0x23, 0x11: 0x20, 3: 0xEA, 5: 0xFD, 0x13: 0xA5}
GATES = {PDM1: 25, PDM2: 26, I2S1: 8, I2S2: 9}
NORMAL, STALL, FAULT, DRAIN_STALL = range(4)


class AudioTest(unittest.TestCase):
    def word(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def injection(self):
        return self.word(self.inject) if self.inject else NORMAL

    def read_rcc(self, _, offset, size, ctx):
        return self.rcc.get(offset, 0)

    def write_rcc(self, _, offset, size, value, ctx):
        if offset == 0 and value:
            # Reset a single selected, clocked peripheral.
            self.assertEqual(self.rcc[8] & value, value)
            if value != 1 << 27:  # I2C1
                base = next(addr for addr, gate in GATES.items() if value == (1 << gate))
                self.regs[base].clear()
                self.fault = self.injection()
                self.ready = False
                self.pos = 0
        elif offset == 0x10:
            self.rcc[8] |= value
        elif offset == 0x18:
            self.rcc[8] &= ~value
        self.rcc[offset] = value

    def powered(self):
        return bool(self.chip[2] & self.chip[0x12] & ~self.chip[4] & PDM_PWREN)

    def tick(self, cpu, _access, address, _size, _value, _ctx):
        self.assertTrue(self.powered())
        self.assertEqual(cpu.mem_read(MIC_PADS, 8), INITIAL_PADS)
        cpu.mem_write(address, struct.pack("<I", 5 | (1 << 16)))
        self.ticks += 1

    def write_i2c(self, cpu, offset, _size, value, _ctx):
        """Follow each register transfer and check the power sequencing on P0.4."""
        self.assertTrue(self.rcc[8] & (1 << 27))
        self.bus[offset] = value
        if offset != 4:
            return
        byte = self.bus[16]
        if value == 3:
            self.assertEqual(byte, 0xB2 if self.index is None else 0xB3)
        elif value == 1:
            self.index = byte
        elif value == 5:
            reg = self.index
            self.index = None
            self.assertIn(reg, (2, 4, 0x12))
            self.assertEqual((byte ^ INITIAL_AW[reg]) & ~PDM_PWREN, 0)
            if reg == 4:
                if byte & PDM_PWREN:
                    self.assertFalse(self.rcc[8] & (1 << 25))
                    self.assertEqual(cpu.mem_read(MIC_PADS, 8), INITIAL_PADS)
                    ignore = self.mic_fault in ("close", "rollback")
                else:
                    self.assertTrue(self.chip[2] & self.chip[0x12] & PDM_PWREN)
                    ignore = self.mic_fault == "direction"
                if ignore and not self.ignored:
                    self.ignored = True
                    byte = self.chip[reg]
            self.chip[reg] = byte
        else:
            self.assertEqual(value, 13)
            if self.index == 0:
                self.assertTrue(self.powered())
                self.assertGreaterEqual(self.ticks, 5)
                self.checked = True
                held_low = self.mic_fault in ("low", "rollback")
                self.bus[16] = self.chip[2] & ~PDM_PWREN if held_low else self.chip[2]
            elif self.index == 0x10 and self.mic_fault == "id":
                self.bus[16] = 0
            else:
                self.bus[16] = self.chip[self.index]
            self.index = None
        self.bus[12] = 0x80 if value == 13 else 0x40

    def sample(self, right=False):
        self.pos += 1
        if self.example:
            return 0x80007FFF if self.pos == 1 else 0xFFF80005
        if self.pos == 1:
            return 0xFFFF0016 if right else 0xFFFF000B
        return 0x7FFF8000

    def read(self, _, offset, size, base):
        self.assertTrue(self.rcc[8] & (1 << GATES[base]))
        regs = self.regs[base]
        if base in (PDM1, PDM2):
            port = 0x20 if self.sf57 else 0x3C
            if offset == port + 8:
                if self.fault == STALL or not self.ready:
                    self.ready = True
                    return 0x44  # Both channels empty
                return 0
            if offset == port + 12:
                return 1 if self.fault == FAULT else 0
            if offset in (port, port + 4):
                self.assertTrue(regs[0] & 1)
                self.assertTrue(self.ready)
                return self.sample(offset == port + 4)
        else:
            if offset == 0x600:
                if self.fault == STALL or not self.ready:
                    self.ready = True
                    return 0x84  # TX full, RX empty
                return 0 if self.fault == DRAIN_STALL else 0x40
            if offset == 0x310:
                return 3 if self.fault == FAULT else 0
            if offset == 0x440:
                self.assertEqual(regs[0x100], 1)
                self.assertTrue(self.ready)
                return self.sample()
        return regs.get(offset, 0)

    def write(self, _, offset, size, value, base):
        self.assertTrue(self.rcc[8] & (1 << GATES[base]))
        self.assertEqual(size, 4)
        regs = self.regs[base]
        regs[offset] = value
        if base in (PDM1, PDM2):
            if offset != 0 or not (value & 1):
                return
            fifo = 0x1C if self.sf57 else 0x38
            self.assertEqual(regs[fifo] & 0xFE, 0xC2)
            self.assertEqual(regs[fifo + 20], 3)
            self.assertEqual(regs[0x10 if self.sf57 else 0x14], 7)
            self.assertFalse(value & 2)
            channels = value >> (9 if self.sf57 else 6)
            self.assertEqual(regs[fifo] & 1, channels == 7)
            self.pdm.append((base, channels, (value >> 2) & 15, regs[8], regs[fifo - 4]))
            if self.example:
                self.assertTrue(self.powered() and self.checked)
                if self.mic_fault == "overflow":
                    self.fault = FAULT
                self.assertEqual(self.word(PADS + 0x68 + 4 * 55) & 255, 153)
                self.assertEqual(self.word(PADS + 0x68 + 4 * 56) & 255, 151)
            else:
                gain = 0x26 * 129 if base == PDM2 else 21 | (33 << 7)
                self.assertEqual(regs[0x14 if self.sf57 else 0x18], gain)
            return

        if offset in (0xB0, 0x100) and value:
            self.assertEqual((regs[0x300], regs[0x480]), (3, 3))
            self.assertFalse(self.sf57 and base == I2S1 and offset == 0xB0)
            if self.sf57:
                self.assertEqual(regs[0x728 if offset == 0x100 else 0x724], 1 << 27)
            if offset == 0x100:
                shared = not (self.sf57 and base == I2S1)
                self.assertEqual(regs.get(0xB0, 0), int(shared))
                self.assertEqual((regs[0x120], regs[0x130], regs[0x190]), (4 * shared, 16, 1))
                self.assertEqual(regs[0x140], regs[0x170] // 2 * 0x10001)
                self.rx.append((base, regs[0x170], regs[0x150], regs[0x500]))
            else:
                self.assertEqual((regs[0x10], regs[0x90]), (16, 16))
                self.assertEqual(regs[0x70], regs[0x20] // 2 * 0x10001)
                self.assertEqual(regs[0xC8], regs[0xA0] >> 2)
                self.tx.append((base, regs[0x20], regs[0x80], regs[0x500], regs[0xA0]))
        if offset == 0x400:
            self.assertEqual((regs[0xB0], regs[0x50]), (1, 4))
            self.assertTrue(self.ready)
            self.words.append(value)

    def boot(self, sf57, *, example=False, mic_fault=None):
        self.sf57 = sf57
        self.example = example
        product = (
            "tests/sram/sf32lb57_lcd_audio" if example else "tests/audio/sf32lb" + ("57" if sf57 else "52")
        )
        prefix = f"{os.environ['TEST_WORKSPACE']}/{product}/firmware"
        files = runfiles.Create()
        image = Path(files.Rlocation(prefix + ".bin")).read_bytes()
        with Path(files.Rlocation(prefix + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            table = elf.get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
            self.inject = symbols.get("audio_injection")

        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(vectors, image)
        cpu.mem_map(0xE000E000, 4096)
        self.pdm, self.rx, self.tx, self.words = [], [], [], []
        initial = 1 << 24  # Unrelated gate
        self.rcc = {8: initial}
        self.regs = {base: {} for base in GATES}
        cpu.mmio_map(RCC, 4096, self.read_rcc, None, self.write_rcc, None)
        for base in GATES:
            if sf57 or base in (PDM1, I2S1):
                cpu.mmio_map(base, 4096, self.read, base, self.write, base)

        if example:
            for address in (PADS, 0x5000B000, 0x500C0000, 0x500CA000):
                cpu.mem_map(address, 4096)
            self.mic_fault = mic_fault
            self.ticks, self.checked, self.ignored = 0, False, False
            self.bus, self.index, self.chip = {0x24: 3}, None, INITIAL_AW.copy()
            cpu.mmio_map(
                I2C1, 4096, lambda _, o, s, c: self.bus.get(o, 0), None, self.write_i2c, None
            )
            cpu.mem_write(MIC_PADS, INITIAL_PADS)
            cpu.hook_add(UC_HOOK_MEM_READ, self.tick, begin=SYSTICK, end=SYSTICK)
            cpu.mem_write(0x500C0008, struct.pack("<I", 0xC0000007))
            uart = {0: 0x1000000D, 12: 48, 0x1C: 0xE0, 0x24: ord("Z")}
            console = bytearray()

            def write_uart(_cpu, offset, _size, value, _ctx):
                if offset == 0x28:
                    console.append(value)
                uart[offset] = value

            cpu.mmio_map(
                0x50084000, 4096, lambda _, o, s, c: uart.get(o, 0), None, write_uart, None
            )

        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=20_000_000, count=25_000_000)
        success = mic_fault in (None, "close")
        self.assertEqual(self.word(symbols["sf_exit_status"]), 0 if success else 5)
        self.assertEqual(self.rcc[8], initial | (12 if example else 0))  # Pinmux, USART1
        self.assertEqual(self.rcc[0], 0)
        if example:
            self.assertEqual(b"peak 8" in console, success)
            self.assertIn(b"SF32LB57-LCD PASS" if success else b"SF32LB57-LCD FAIL", console)
            self.assertEqual(cpu.mem_read(MIC_PADS, 8), INITIAL_PADS)
            self.assertEqual(self.chip, INITIAL_AW)
            self.assertEqual(self.ignored, mic_fault in ("direction", "rollback", "close"))
            self.assertEqual(self.checked, mic_fault not in ("id", "direction"))

    def test_sf32lb57_lcd_mic(self):
        self.boot(True, example=True)
        self.assertEqual(self.pdm, [(PDM1, 1, 4, 75, 9)])

    def test_sf32lb57_lcd_mic_cleanup(self):
        for fault in ("id", "direction", "low", "rollback", "overflow", "close"):
            with self.subTest(fault=fault):
                self.boot(True, example=True, mic_fault=fault)
                self.assertEqual(bool(self.pdm), fault in ("overflow", "close"))

    def test_both_series(self):
        for sf57 in (False, True):
            with self.subTest(sf57=sf57):
                self.boot(sf57)
                self.assertEqual(self.words, [0xFFFF000B, 0x7FFF8000] * 4)
                if sf57:
                    self.assertEqual(self.pdm[0], (PDM1, 1, 4, 75, 1))
                    self.assertEqual(self.pdm[1], (PDM1, 2, 4, 75, 9))
                    self.assertIn((PDM2, 7, 6, 281, 8), self.pdm)
                    self.assertEqual(self.pdm[-1], (PDM1, 1, 4, 281, 8))
                    self.assertIn((I2S1, 1500, 30, 0x20100), self.rx)
                else:
                    self.assertEqual(self.pdm[0], (PDM1, 1, 4, 75, 0x1000))
                    self.assertEqual(self.pdm[1], (PDM1, 2, 6, 50, 0))
                    self.assertIn((PDM1, 7, 6, 25, 0), self.pdm)
                    self.assertEqual(self.pdm[-1], (PDM1, 1, 4, 281, 0))
                full = I2S2 if sf57 else I2S1
                self.assertIn((full, 1500, 30, 0x20100, 0), self.tx)
                self.assertIn((full, 128, 2, 0x80104, 4), self.tx)
                self.assertEqual(self.rx[-1], (full, 128, 2, 0x80104))


if __name__ == "__main__":
    unittest.main()
