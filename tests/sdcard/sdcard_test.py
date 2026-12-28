"""Exercise native SD identification, 512-byte FIFO transfers and controller release."""

import binascii
import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, PADS, HOST1, HOST2 = 0x20000000, 0x50000000, 0x50003000, 0x50045000, 0x50046000
(
    NO_CARD,
    ECHO,
    BAD_INDEX,
    CRC,
    DATA_TIMEOUT,
    WRITE_REJECT,
    SDSC,
    PROTECTED,
    LATE_CRC,
    LATE_TIMEOUT,
) = range(1, 11)


class Card:
    def __init__(self, test, base):
        self.test = test
        self.gate = 16 if base == HOST1 else 32
        self.commands = []
        self.written = {}
        self.reset()
        test.cpu.mmio_map(base, 4096, self.read, None, self.write, None)

    def reset(self):
        self.regs = {0: 0, 48: 1}
        self.pending = self.attempts = 0
        self.rca = 0
        self.width = 1
        self.fifo = bytearray()
        self.busy_polls = 0

    def data_done(self):
        self.regs[0] |= 0x30  # DATA_BUSY and DATA_DONE overlap.
        self.busy_polls = 3

    def read(self, cpu, offset, size, _):
        self.test.assertTrue(self.test.gates & self.gate)
        if offset == 0 and self.busy_polls and not self.fifo:
            self.busy_polls -= 1
            if not self.busy_polls:
                self.regs[0] &= ~0x10
                self.regs[0] |= {LATE_CRC: 64, LATE_TIMEOUT: 128}.get(self.test.fault(), 0)
        if offset == 512:
            self.test.assertGreaterEqual(len(self.fifo), 4)
            word = self.fifo[:4]
            del self.fifo[:4]
            return int.from_bytes(word, "little")
        return self.regs.get(offset, 0)

    def write(self, cpu, offset, size, value, _):
        self.test.assertTrue(self.test.gates & self.gate)
        if offset == 0:
            if value & 32:
                self.test.assertFalse(self.busy_polls, "data status cleared before idle")
            self.regs[0] &= ~value
            return
        if offset == 512:
            self.test.assertTrue(self.regs[36] & 1)
            self.fifo.extend(value.to_bytes(4, "little"))
            if len(self.fifo) == 512:
                if self.test.fault() != LATE_TIMEOUT:
                    self.written[self.regs[8]] = bytes(self.fifo)
                self.fifo.clear()
                self.pending = 1
                self.data_done()
        else:
            if offset in (4, 36):
                self.test.assertFalse(self.busy_polls, "command or DCR write while data is busy")
            self.regs[offset] = value
            if offset == 4:
                self.command(value >> 18, self.regs[8])

    def command(self, index, arg):
        self.test.assertEqual(self.regs[52], 3)
        self.test.assertEqual(
            self.regs[4] & 0x30101,
            0x101 | (0 if index == 0 else 0x30000 if index in (2, 9) else 0x10000),
        )
        self.test.assertEqual(self.regs[0] & 0x100E, 0)
        self.test.assertFalse(self.regs[48] & 1)
        self.commands.append(index)
        self.regs[0] |= 2
        self.regs[12] = index
        self.regs[16] = 0
        fault = self.test.fault()
        if index == 0:
            self.test.assertEqual(self.regs[48] >> 8, 119)
            self.regs[0] = 1 << 12
        elif index == 8:
            self.test.assertEqual(arg, 0x1AA)
            if fault == NO_CARD:
                self.regs[0] = 8
            self.regs[16] = 0x1AB if fault == ECHO else arg
        elif index == 55:
            self.test.assertEqual(arg, self.rca)
            self.regs[16] = 32
        elif index == 41:
            self.test.assertEqual(self.commands[-2], 55)
            self.test.assertEqual(arg, 0x40FF8000)
            self.regs[0] |= 4  # R3 has no CRC
            self.regs[16] = 0xFF8000 | (0 if fault == SDSC else 1 << 30)
            if self.attempts:
                self.regs[16] |= 1 << 31
            self.attempts += 1
        elif index == 2:
            self.test.assertEqual(self.attempts, 2)
        elif index == 3:
            self.regs[12] = 5 if fault == BAD_INDEX else index
            self.regs[16] = self.rca = 0x12340000
        elif index == 9:
            self.test.assertEqual(arg, self.rca)
            if fault == SDSC:
                csd = (9 << 80) | (2047 << 62) | (4 << 47)
            else:
                csd = (1 << 126) | (0x3FFFFF << 48)
                if fault == PROTECTED:
                    csd |= 1 << 12
            for i in range(4):
                self.regs[16 + 4 * i] = (csd >> (8 + 32 * i)) & 0xFFFFFFFF
        elif index in (7, 13):
            self.test.assertEqual(arg, self.rca)
            self.regs[16] = 0xE00 if self.pending else 0x900
            self.pending = 0
        elif index == 16:
            self.test.assertEqual((fault, arg), (SDSC, 512))
        elif index == 6:
            self.test.assertEqual((self.commands[-2], arg), (55, 2))
            self.width = 4
        elif index in (17, 24):
            self.test.assertEqual(self.pending, 0)
            self.test.assertEqual(self.regs[48] >> 8, 3 if self.test.example else 2)
            self.test.assertEqual(self.regs[40], 511)
            control = 511 << 16 | 256 | (2048 if self.width == 4 else 0)
            self.test.assertEqual(self.regs[36], control | (513 if index == 17 else 0))
            if index == 24:
                self.test.assertFalse(self.test.example)
                if fault == WRITE_REJECT:
                    self.regs[16] = 1 << 26
                return
            if fault == CRC:
                self.regs[0] |= 96
            elif fault == DATA_TIMEOUT:
                self.regs[0] |= 128
            else:
                if fault == SDSC:
                    self.test.assertEqual(arg, 7 * 512)
                    arg //= 512
                self.fifo = bytearray((i + arg) % 256 for i in range(512))
                self.data_done()
        else:
            self.test.fail(f"unexpected CMD{index}")


class CardTest(unittest.TestCase):
    def word(self, addr):
        return int.from_bytes(self.cpu.mem_read(addr, 4), "little")

    def fault(self):
        return self.word(self.inject) if self.inject else self.failure

    def clock(self, cpu, offset, size, value, _):
        if offset == 4 and value:
            for card in self.cards:
                if value & card.gate:
                    self.assertTrue(self.gates & card.gate)
                    card.reset()
        elif offset == 20:
            self.gates |= value
        elif offset == 28:
            self.gates &= ~value
        self.rcc[offset] = value

    def boot(self, name, fault=0):
        self.failure = fault
        key = f"{os.environ['TEST_WORKSPACE']}/{name}/firmware"
        files = runfiles.Create()
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        plan = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())
        self.example = plan["board"] == "sf32lb57-lcd"
        app = plan["images"]["app"]
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            sym = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in sym.iter_symbols()}
        self.inject = symbols.get("inject")
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(app["code"]["origin"], image)
        cpu.mem_map(0xE000E000, 4096)
        self.gates, self.rcc = 64, {}  # An unrelated gate

        def read(cpu, offset, size, _):
            return self.gates if offset == 12 else self.rcc.get(offset, 0)

        cpu.mmio_map(RCC, 4096, read, None, self.clock, None)
        self.cards = [Card(self, HOST1)]
        if name.endswith("57"):
            self.cards.append(Card(self, HOST2))
        tick = 0xE000E010

        def ready(core, *_):
            core.mem_write(tick, struct.pack("<I", 5 | (1 << 16)))

        cpu.hook_add(UC_HOOK_MEM_READ, ready, begin=tick, end=tick)
        if self.example:
            self.setup_board()
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, count=2500000, timeout=3000000)
        self.assertEqual(self.word(symbols["sf_exit_status"]), 4 if fault else 0)
        self.assertEqual(self.gates, 64)
        for card in self.cards:
            self.assertTrue(card.commands)
            self.assertFalse(card.regs.get(52, 0))
            if not self.example:
                expected = {i + 9: bytes((x + 3 + i) % 256 for x in range(512)) for i in range(2)}
                self.assertEqual(card.written, expected)
            else:
                self.assertEqual(self.cpu.mem_read(PADS, 4096), self.saved)
                self.assertEqual(card.commands[-1], 8 if fault else 17)
                self.assertIn(b"SF32LB57-LCD FAIL" if fault else b"sector 0 CRC32", self.console)

    def setup_board(self):
        cpu = self.cpu
        cpu.mem_map(PADS, 4096)
        cpu.mem_write(PADS + 0x88, b"\x40\0\0\0" * 3)
        self.saved = cpu.mem_read(PADS, 4096)
        cpu.mem_map(0x5000B000, 4096)
        cpu.mem_map(0x500C0000, 4096)
        cpu.mem_map(0x500CA000, 4096)
        cpu.mem_write(0x500C0008, struct.pack("<I", 0xC0000007))
        self.console = bytearray()
        uart = {0: 0x1000000D, 12: 48, 0x1C: 0xE0, 0x24: ord("Z")}

        def uart_write(cpu, offset, size, value, _):
            if offset == 0x28:
                self.console.append(value)
            uart[offset] = value

        cpu.mmio_map(0x50084000, 4096, lambda c, o, s, u: uart.get(o, 0), None, uart_write, None)
        self.data = bytearray()

        def crc_write(cpu, offset, size, value, _):
            if offset == 0:
                self.data.extend(value.to_bytes(4, "little"))

        def crc_read(cpu, offset, size, _):
            if not offset:
                return binascii.crc32(self.data) ^ 0xFFFFFFFF
            return int(offset == 4)

        cpu.mmio_map(0x50048000, 4096, crc_read, None, crc_write, None)

    def test_controllers(self):
        for name in ["sf32lb52", "sf32lb57"]:
            with self.subTest(name=name):
                self.boot("tests/sdcard/" + name)

    def test_sf32lb57_lcd_read_only(self):
        self.boot("tests/sram/sf32lb57_lcd_sdcard")
        self.assertEqual(self.data, bytes(range(256)) * 2)

    def test_missing_card(self):
        self.boot("tests/sram/sf32lb57_lcd_sdcard", NO_CARD)


if __name__ == "__main__":
    unittest.main()
