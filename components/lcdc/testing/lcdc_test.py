"""Execute the LCDC API on ARM against the SF32LB57 register interface."""

import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, LCDC = 0x20000000, 0x50000000, 0x50008000
GATE = 1 << 7


class LcdcTest(unittest.TestCase):
    def test_clocks_and_transactions(self):
        for fast in (False, True):
            with self.subTest(fast=fast):
                self.boot(fast)

    def boot(self, fast):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/components/lcdc/testing/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        ram = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())["images"]["app"][
            "ram"
        ]
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            symbols = elf.get_section_by_name(".symtab")
            result = symbols.get_symbol_by_name("sf_exit_status")[0]["st_value"]
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(vectors, image)
        cpu.mem_map(0xE000E000, 4096)

        source = 0x30003 if fast else 0x20001
        rcc = {0: 4, 8: 1, 0x20: source, 0x2C: 9 << 2}
        lcd = {}
        commands = []
        frames = []
        scans = []
        scanouts = []
        flips = []
        markers = []
        resets = []

        def write_rcc(_core, offset, size, value, _):
            self.assertEqual(size, 4)
            if offset == 0x10:
                rcc[8] |= value
            elif offset == 0x18:
                rcc[8] &= ~value
            elif offset == 0:
                self.assertTrue(rcc[8] & GATE)
                if value & GATE:
                    resets.append(True)
                    lcd.clear()
            else:
                self.assertEqual(offset, 0x20)
            rcc[offset] = value

        def read(_core, offset, _size, regs):
            if regs is lcd:
                self.assertTrue(rcc[8] & GATE)
                if offset == 4:
                    return lcd.pop(4, 0)
                if offset == 8 and lcd.get(0xC0) and len(scans) < 2:
                    scans.append(lcd[8])
                    lcd[8] |= 1 << 18
                # An underrun coincides with the second marker of flip 2.
                # On flip 3 only one fresh marker arrives.
                if (
                    offset == 8
                    and lcd.get(0xC0)
                    and flips
                    and not lcd[8]
                    and (len(flips) != 3 or not markers[-1])
                ):
                    markers[-1] += 1
                    lcd[8] = 1 << 18
                    if len(flips) == 2 and markers[-1] == 2:
                        lcd[8] |= 1 << 19
            return regs.get(offset, 0)

        def write(_core, offset, size, value, _):
            self.assertEqual(size, 4)
            self.assertTrue(rcc[8] & GATE)
            self.assertEqual(rcc[0], 4)
            self.assertEqual(rcc[0x20], source & 0xFFFF)
            if offset == 8:  # Raw status is W1C.
                lcd[8] = lcd.get(8, 0) & ~value
                return
            lcd[offset] = value
            if offset == 0x2C and lcd.get(0xC0):
                flips.append(value)
                markers.append(0)
                lcd[8] = 1 << 18  # Stale line marker on source update.
            if offset == 0x0C and lcd.get(0xC0) and value & 4:
                self.assertEqual(value & 14, 14)
                self.assertEqual(lcd[8], 0)
            if offset == 0xC0 and value == 1:
                self.assertEqual(lcd[0x70] & 0xE03F, 0xA00C)
                self.assertEqual(bool(lcd[0x70] & (1 << 26)), fast)
                self.assertEqual((lcd[0x70] >> 21) & 15, 1)
                self.assertEqual(lcd[0xAC], (24 << 16) | 3)
                self.assertEqual(lcd[0xB0], (136 << 16) | 21)
                self.assertEqual(lcd[0xB4], (160 << 16) | 12)
                self.assertEqual(lcd[0xB8], (1024 << 16) | 4)
                self.assertEqual(lcd[0xBC], 0x1D02)
                self.assertEqual(lcd[0x14], (3 << 16) | 1023)
                self.assertEqual(lcd[0x24], lcd[0x14])
                self.assertEqual(lcd[0x1C], (1 << 29) | (2048 << 13) | 0xFF8)
                self.assertFalse(lcd[0x18] & (1 << 26))
                self.assertEqual(lcd[0x138] & 63, 0)
                self.assertEqual(lcd[0x13C] - lcd[0x138], 4096)
                self.assertGreaterEqual(lcd[0x2C], ram["origin"])
                self.assertLessEqual(lcd[0x2C] + 4 * 1024 * 2, ram["origin"] + ram["size"])
                scanouts.append(lcd[0x2C])
                lcd[8] = (12 if len(scanouts) == 1 else 4) << 16
                return
            if offset not in (0x80, 0):
                return
            config, spi = lcd[0x70], lcd[0x8C]
            self.assertEqual(config & 0x183F, 0x804)
            self.assertEqual(spi & 0x760FE000, 0x06040000)
            div = ((config >> 21) & 15) * ((lcd[0x90] >> 17) & 255)
            self.assertFalse(lcd[0x90] & 0x1E000)
            hz = (240 if fast else 48) // div
            cs_end = bool(spi & (1 << 27))
            if offset == 0x80:
                self.assertIn(value, (4, 5, 11))
                self.assertEqual((spi >> 24) & 1, int(value == 11))
                if value == 11:
                    self.assertEqual((spi >> 20) & 15, 2)
                    lcd[0x88] = 0x331100
                else:
                    self.assertEqual((spi >> 20) & 15, 12)
                commands.append((value, lcd[0x84], cs_end, hz))
                if lcd[0x84] == 0x03000A00:
                    lcd[0x80] = 16  # Single-command timeout requires reset.
                return

            self.assertEqual(value, 1)
            self.assertTrue(cs_end)
            self.assertEqual(hz, 48)
            self.assertEqual(lcd[8], 0)
            self.assertTrue(lcd[0x18] & (1 << 26))  # Bypass external line buffers.
            self.assertEqual(lcd[0x1C], (1 << 29) | (8 << 13) | 0xFF8)
            self.assertEqual((lcd[0x10], lcd[0x20]), (0, 0))
            self.assertEqual((lcd[0x14], lcd[0x24]), (0x10003, 0x10003))
            frames.append(cpu.mem_read(lcd[0x2C], 8))
            lcd[8] = [3, 0, 1, 1, 3, 0, 1, 1, 1][len(frames) - 1] << 16
            if len(frames) > 3:
                self.assertEqual(lcd[0x0C] & 3, 3)
                self.assertEqual(cpu.mem_read(0xE000E43F, 1)[0], 5 << 5)
                self.assertTrue(cpu.mem_read(0xE000E107, 1)[0] & 0x80)
            if len(frames) == 7:
                lcd[4] = 1  # EOF is visible one status read before BUSY clears.
            if len(frames) == 8:
                lcd[0x80] = 16  # BUSY persists until the stalled controller is reset.

        cpu.mmio_map(RCC, 4096, read, rcc, write_rcc, None)
        cpu.mmio_map(LCDC, 4096, read, lcd, write, None)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=5_000_000, count=12_000_000)
        self.assertEqual(int.from_bytes(cpu.mem_read(result, 4), "little"), 0)
        self.assertEqual((rcc[0], rcc[8], rcc[0x20]), (4, 1, source & 0xFFFF))
        # Each rate that the dividers cannot make claims and releases the controller.
        self.assertEqual(len(resets), 17 if fast else 19)
        self.assertEqual(scans, [8 << 16, 0])
        self.assertEqual(markers, [2, 2, 1, 2])
        front, back = scanouts[0], flips[0]
        self.assertNotEqual(front, back)
        self.assertEqual(scanouts, [front, front, back, back])
        self.assertEqual(flips, [back, front, front, front])
        self.assertEqual(frames, [struct.pack("<4H", 0xF800, 0x07E0, 0x001F, 0xFFFF)] * 9)
        self.assertEqual(
            commands,
            [
                (4, 0x03000400, False, 2),
                (11, 0x03000400, True, 2),
                (4, 0x02001100, True, 48),
                (4, 0x02002A00, False, 48),
                (5, 0x0008018D, True, 48),
                *[(4, 0x32002C00, False, 48)] * 3,
                (4, 0x03000A00, False, 2),
                (4, 0x02002800, True, 48),
                (4, 0x03000A00, False, 48),
                *[(4, 0x32002C00, False, 48)] * 6,
            ],
        )


if __name__ == "__main__":
    unittest.main()
