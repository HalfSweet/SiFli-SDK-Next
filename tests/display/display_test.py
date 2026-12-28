"""Boot SF32LB57-LCD firmware, run LVGL and inspect RGB565 pixels presented to LCDC1.

Only the physical PSRAM probes and delays are replaced. The emulated LCDC1
defers completion until a wait, exercising the linked ISR and polling fallback.
"""

import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (
    UC_ARM_REG_IPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_PRIMASK,
    UC_ARM_REG_R0,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

RAM, PSRAM, IPC = 0x20000000, 0x60000000, 0x2007F800
RCC, PADS, LCDC, EFUSE = 0x50000000, 0x50003000, 0x50008000, 0x5000C000
UART, I2C, TIMER = 0x50084000, 0x5009C000, 0x500B0000
LCDC_IRQ = 63
EOF, OVERFLOW, LINE, UNDERRUN = 1, 2, 4, 8
STRIP_BYTES, FRAME_BYTES, POOL_BYTES = 390 * 20 * 2, 1024 * 600 * 2, 0x400000
INITIAL = {0x10: 0x23, 3: 0xCE, 5: 0xA4, 0x13: 0x6B}
QSPI = {29: 123, 31: 124, 39: 127, 38: 128, 37: 129, 30: 130}
DPI = {
    11: 60,
    48: 121,
    49: 122,
    51: 123,
    50: 124,
    **dict(zip(range(24, 32), range(127, 135), strict=True)),
    **dict(zip((32, 33, 37, 38, 39, 40, 41, 42), range(135, 143), strict=True)),
    **dict(zip((43, 44, 45, 52, 53, 54, 46, 47), range(143, 151), strict=True)),
}


class DisplayTest(unittest.TestCase):
    def get(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def put(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value))

    def read(self, _cpu, offset, _size, regs):
        if regs is self.rcc and offset == 0x2C and regs[offset] & 1:
            return regs[offset] | (1 << 31)  # DLL1 locked
        if regs is self.lcd and offset == 8:
            raw = regs.get(8, 0)
            return raw | ((raw >> 16) & regs.get(12, 0))
        return regs.get(offset, 0)

    def write(self, _cpu, offset, _size, value, regs):
        if regs is self.rcc:
            if offset == 0x10:
                regs[8] |= value
            elif offset == 0x18:
                regs[8] &= ~value
            elif offset == 0 and value & 0x80:
                self.assertTrue(self.pending is None, "reset while LCDC owns pixels")
                self.lcd.clear()
        elif regs is self.uart and offset == 0x28:
            self.console.append(value)
        elif regs is self.bus and offset == 4:
            self.i2c(value)
        elif regs is self.lcd:
            self.assertTrue(self.rcc[8] & 0x80)
            if offset == 8:
                regs[8] = regs.get(8, 0) & ~value
                return
            if offset == 0x80:
                self.single(value)
            elif offset == 0 and value == 1:
                self.layer()
            elif offset == 0xC0 and value == 1:
                self.scanout()
            elif offset == 0x2C and regs.get(0xC0):
                self.present(value)
        regs[offset] = value

    def i2c(self, command):
        """Model the AW9523 register pointer, repeated START and P1 readback."""
        self.assertTrue(self.rcc[8] & (1 << 27))
        byte = self.bus[16]
        if command == 3:
            self.assertEqual(byte, 0xB2 if self.index is None else 0xB3)
        elif command == 1:
            self.index = byte
        elif command == 5:
            self.assertIn(self.index, (3, 5, 0x13))
            self.assertEqual(byte & 0x7F, INITIAL[self.index] & 0x7F)
            self.chip[self.index] = byte
            if self.index == 3:
                self.reset.append(byte >> 7)
            self.index = None
        else:
            self.assertEqual(command, 13)
            self.bus[16] = self.chip[self.index]
            self.index = None
        self.bus[12] = 0x80 if command == 13 else 0x40

    def single(self, trigger):
        self.assertFalse(self.dpi)
        self.assertTrue(self.pending is None, "command during transfer")
        self.assertTrue(self.chip[3] & self.chip[0x13] & ~self.chip[5] & 0x80)
        word = self.lcd[0x84]
        if trigger == 4:
            self.command = (word >> 8) & 255
            prefix = {4: 3, 0x2C: 0x32}.get(self.command, 2)
            self.assertEqual(word, (prefix << 24) | (self.command << 8))
            self.commands.append(self.command)
        elif trigger == 11:
            self.assertEqual(self.command, 4)
            self.lcd[0x88] = 0 if self.fault == "absent" else 0x331100
        else:
            self.assertEqual(trigger, 5)
            self.panel[self.command] = word

    def layer(self):
        """Assemble each memory-write command in the selected CO5300 window."""
        self.assertTrue(self.pending is None, "concurrent transfers")
        self.assertEqual(self.commands[-3:], [0x2A, 0x2B, 0x2C])
        self.assertEqual((self.panel[0xC4], self.panel[0x3A]), (0x80, 0x55))
        x, right = divmod(self.panel[0x2A], 65536)
        y, bottom = divmod(self.panel[0x2B], 65536)
        w, h = right - x + 1, bottom - y + 1
        self.assertTrue(0 <= x <= right < 390 and 0 <= y <= bottom < 450)
        self.assertEqual((x | y | w | h) & 1, 0)
        self.assertEqual(self.lcd[0x14], (h - 1) << 16 | (w - 1))
        self.assertEqual(self.lcd[0x24], self.lcd[0x14])
        self.assertEqual((self.lcd[0x1C] >> 13) & 0x7FFF, w * 2)
        src = self.lcd[0x2C]
        self.assertTrue(0x20050000 <= src <= IPC - w * h * 2)
        self.assertLessEqual(w * h * 2, STRIP_BYTES)
        if not self.sources:
            self.other = self.cpu.mem_read(src + STRIP_BYTES, STRIP_BYTES)
        else:
            self.assertEqual(src, self.sources[0] + len(self.sources) % 2 * STRIP_BYTES)
        self.sources.append(src)
        self.pending = self.cpu.mem_read(src, w * h * 2)
        self.window = x, y, w, h

    def transfer(self):
        x, y, w, h = self.window
        for row in range(h):
            start = ((y + row) * 390 + x) * 2
            self.gram[start : start + w * 2] = self.pending[row * w * 2 : (row + 1) * w * 2]
        self.transferred += w * h

    def scanout(self):
        self.assertTrue(self.dpi)
        self.assertTrue(self.chip[3] & self.chip[0x13] & ~self.chip[5] & 0x80)
        self.assertEqual(self.lcd[0xB8], (1024 << 16) | 600)
        self.assertEqual(self.lcd[0xBC], 0x1D02)
        self.assertEqual(self.lcd[0x24], (599 << 16) | 1023)
        self.assertEqual((self.lcd[0x1C] >> 13) & 0x7FFF, 2048)
        self.assertTrue(self.lcd[0x70] & (1 << 26))
        if self.frame is None:
            self.frame = self.allocation = self.lcd[0x2C]
            self.assertTrue(PSRAM <= self.frame <= PSRAM + POOL_BYTES - 2 * FRAME_BYTES)
            self.front = self.cpu.mem_read(self.frame, FRAME_BYTES)
        else:
            self.assertEqual(self.fault, "underrun")
            self.assertEqual(self.lcd[0x2C], self.frame)
            self.assertTrue(self.cpu.mem_read(self.frame, FRAME_BYTES) == self.front)
            self.restarts += 1
        # The last MPU region covers the full bank, outer-shareable XN with
        # non-cacheable attribute index 0. Only the scanout heap grants LCDC.
        self.assertEqual(self.get(0xE000ED9C), 0x60000013)
        self.assertEqual(self.get(0xE000EDA0), 0x60FFFFE1)
        self.assertEqual(self.get(0xE000EDC0) & 255, 0x44)
        for reg in (0x138, 0x13C):
            self.assertTrue(0x20050000 <= self.lcd[reg] <= IPC - 4096)
            self.assertEqual(self.lcd[reg] % 64, 0)
        self.assertNotEqual(self.lcd[0x138], self.lcd[0x13C])

    def present(self, src):
        self.assertTrue(self.pending is None, "concurrent flips")
        self.assertTrue(self.cpu.mem_read(self.frame, FRAME_BYTES) == self.front, "front modified")
        self.assertNotEqual(self.frame, src)
        self.assertIn(src, (self.allocation, self.allocation + FRAME_BYTES))
        # A marker from immediately before the SRC write must be discarded.
        self.lcd[8] = LINE << 16
        self.sources.append(src)
        self.pending = self.cpu.mem_read(src, FRAME_BYTES)

    def nvic(self, _cpu, _access, address, _size, value, _ctx):
        if value & (1 << (LCDC_IRQ % 32)):
            self.enabled = address == 0xE000E104

    def signal(self, event, *, irq):
        self.assertTrue(self.enabled)
        self.assertTrue(self.lcd[12] & event)
        self.assertEqual(self.lcd.get(8, 0), 0)
        self.lcd[8] = event << 16
        if not irq:
            return
        # Unicorn has no NVIC. Enter the real exception vector with IPSR set.
        cpu = self.cpu
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PRIMASK), 0)
        self.assertEqual(cpu.mem_read(0xE000E400 + LCDC_IRQ, 1), b"\xa0")
        saved = cpu.context_save()
        stop = RAM + 0xFFFC
        cpu.reg_write(UC_ARM_REG_IPSR, LCDC_IRQ + 16)
        cpu.reg_write(UC_ARM_REG_LR, stop | 1)
        cpu.emu_start(self.vector, stop, count=10000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), stop)
        self.assertEqual(self.lcd.get(8, 0), 0)
        cpu.context_restore(saved)

    def complete(self):
        src = self.sources[-1]
        self.assertEqual(self.lcd[0x2C], src)
        pixels = self.cpu.mem_read(src, len(self.pending))
        self.assertTrue(pixels == self.pending, "in-flight source modified")
        use_irq = len(self.sources) % 2 == 1
        if self.dpi:
            # A line-1 marker just after changing SRC can belong to the old frame.
            self.signal(LINE, irq=True)
            self.assertTrue(self.enabled)
            self.assertEqual(self.lcd[0x2C], src)
            self.assertTrue(self.cpu.mem_read(self.frame, FRAME_BYTES) == self.front)
            if self.fault == "underrun" and self.levels:
                event = UNDERRUN
            else:
                event = LINE
                self.frame, self.front = src, pixels
        else:
            if len(self.sources) == 1:
                # Rendering the next strip overlaps transfer of the first.
                other = self.cpu.mem_read(src + STRIP_BYTES, STRIP_BYTES)
                self.assertTrue(other != self.other, "second strip not rendered before first EOF")
            if self.fault == "overflow":
                event = OVERFLOW
            else:
                event = EOF
                self.transfer()
        self.pending = None
        self.signal(event, irq=use_irq)

    def capture(self):
        self.assertTrue(self.pending is None, "display not drained before sleep")
        for pad, signal in (DPI if self.dpi else QSPI).items():
            self.assertEqual(self.get(PADS + 0x68 + pad * 4) & 255, signal, f"PA{pad}")
        if self.dpi:
            width, height, margin = 1024, 600, 60
            self.assertEqual(self.lcd[0xC0] & 1, 1)
            self.assertEqual(self.get(TIMER + 32), 16)
            self.assertEqual(self.get(TIMER + 44), 479)
            self.levels.append(self.get(TIMER + 56))
            frame = self.cpu.mem_read(self.frame, width * height * 2)
        else:
            width, height, margin = 390, 450, 30
            self.levels.append(self.panel[0x51])
            if not self.frames:
                self.assertEqual(self.transferred, 390 * 450)
            frame = self.gram
        # A changing label alone would miss a dropped indicator draw task.
        percent = (35, 72, 50)[len(self.levels) - 1]
        start = ((height - 79) * width + margin) * 2
        span = width - 2 * margin
        row = struct.unpack_from(f"<{span}H", frame, start)
        filled = sum(pixel >> 11 == 31 for pixel in row)
        self.assertAlmostEqual(filled, span * percent // 100, delta=1)
        self.assertEqual(row[-10], 0x31EB)
        # Centre samples of the calibration dots also detect swapped bytes.
        last = ((height - 38) * width + width - margin - 5) * 2
        swatches = [struct.unpack_from("<H", frame, last - i * 34)[0] for i in range(5, -1, -1)]
        self.assertEqual(swatches, [0xFBAD, 0xFDEE, 0xFEF2, 0x6EB6, 0x757F, 0xC49D])
        self.frames.add(bytes(frame))

    def intercept(self, cpu, _address, _size, name):
        if name == "sf_lvgl_display_wait":
            if self.pending is not None:
                cpu.emu_stop()
            return
        if name == "sf_sleep_ms":
            if cpu.reg_read(UC_ARM_REG_R0) == 1200:
                self.capture()
        elif name == "sf_free":
            if cpu.reg_read(UC_ARM_REG_R0) == self.allocation:
                self.assertFalse(self.rcc[8] & 0x80)
                self.assertFalse(self.freed)
                self.freed = True
            return
        else:
            # Simulate the physical PSRAM probe. Device publication, MPU
            # setup, heap allocation and DMA grant checks run in firmware.
            cpu.reg_write(UC_ARM_REG_R0, 1)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def boot(self, *, dpi=False, fault=None):
        self.dpi, self.fault = dpi, fault
        self.pending, self.sources, self.enabled = None, [], False
        self.index, self.frame, self.freed, self.restarts = None, None, False, 0
        self.panel, self.frames, self.transferred = {}, set(), 0
        self.reset, self.commands, self.levels = [], [], []
        self.chip, self.gram, self.console = INITIAL.copy(), bytearray(390 * 450 * 2), bytearray()
        files = runfiles.Create()
        product = "sf32lb57_lcd_lvgl_dpi" if dpi else "sf32lb57_lcd_lvgl"
        key = f"{os.environ['TEST_WORKSPACE']}/tests/sram/{product}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        app = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())["images"]["app"]
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            table = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(RAM, b"\xa5" * 0x80000)
        cpu.mem_write(app["code"]["origin"], image)
        for page in (0xE000E000, PADS, 0x5000B000, 0x500C0000, 0x500CA000):
            cpu.mem_map(page, 4096)
        self.put(0x500C0008, 0xC0000007)
        self.rcc = {8: 0, 0x20: 0x1001, 0x24: 0x24101, 0x2C: 0x0203FA40}
        self.lcd, self.bus = {}, {0x24: 3}
        self.uart = {0: 0x1000000D, 12: 48, 0x1C: 0xE0, 0x24: ord("Z")}
        for address, regs in (
            (RCC, self.rcc),
            (I2C, self.bus),
            (UART, self.uart),
            (LCDC, self.lcd),
            (EFUSE, {8: 1, 0x50: 0xA1, 0x5C: 14 << 12}),
        ):
            cpu.mmio_map(address, 4096, self.read, regs, self.write, regs)
        self.vector = self.get(app["code"]["origin"] + 4 * (16 + LCDC_IRQ))
        self.assertEqual(self.vector, symbols["LCDC1_IRQHandler"] | 1)
        self.assertNotEqual(self.vector, symbols["Default_Handler"] | 1)
        for address in (0xE000E104, 0xE000E184):
            cpu.hook_add(UC_HOOK_MEM_WRITE, self.nvic, begin=address, end=address)
        hooks = ["sf_sleep_ms", "sf_lvgl_display_wait"]
        if dpi:
            pools = [span for span in app["dma_grants"] if span["external"]]
            self.assertEqual(len(pools), 1)
            self.assertEqual(pools[0]["masters"], ["lcdc"])
            self.assertEqual((pools[0]["base"], pools[0]["size"]), (PSRAM, POOL_BYTES))
            cpu.mem_map(PSRAM, POOL_BYTES)
            cpu.mem_map(TIMER, 4096)
            self.put(0xE000ED90, 12 << 8)
            hooks += ["sf57_psram_prepare", "sf57_psram_start", "sf_free"]
        for name in hooks:
            pc = symbols[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, self.intercept, name, begin=pc, end=pc)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        for _ in range(256):
            cpu.emu_start(pc, 0, timeout=10_000_000)
            if self.pending is None:
                break
            self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), symbols["sf_lvgl_display_wait"] & ~1)
            self.complete()
            pc = cpu.reg_read(UC_ARM_REG_PC) | 1
        else:
            self.fail("too many LCDC requests")
        expected = {None: 0, "absent": 8, "underrun": 5, "overflow": 5}
        self.assertEqual(self.get(symbols["sf_exit_status"]), expected[fault], self.console)
        self.assertIn(b"SF32LB57-LCD FAIL" if fault else b"SF32LB57-LCD PASS", self.console)
        self.assertFalse(self.enabled)
        self.assertEqual(self.rcc[8] & ((1 << 27) | (1 << 16) | 0x80), 0)
        self.assertEqual(self.chip, INITIAL)
        self.assertEqual(self.reset, [0, 1] if dpi else [0, 1, 0, 1])
        for pad in DPI if dpi else QSPI:
            self.assertEqual(self.get(PADS + 0x68 + pad * 4), 0)
        self.assertEqual(cpu.mem_read(IPC, 2048), b"\xa5" * 2048)

    def test_display_dependencies(self):
        key = f"{os.environ['TEST_WORKSPACE']}/tests/display/forbidden_deps"
        self.assertEqual(Path(runfiles.Create().Rlocation(key)).read_text().strip(), "")

    def test_qspi(self):
        self.boot()
        self.assertEqual(len(set(self.sources)), 2)
        self.assertEqual(self.commands[-2:], [0x28, 0x10])
        self.assertEqual(self.levels, [89, 184, 128])
        self.assertEqual(len(self.frames), 3)

    def test_qspi_overflow_stops_render_and_restores_board(self):
        self.boot(fault="overflow")
        self.assertEqual(len(self.sources), 1)
        self.assertFalse(self.levels)
        self.assertEqual(self.commands[-2:], [0x28, 0x10])

    def test_unrecognized_panel_restores_board(self):
        self.boot(fault="absent")
        self.assertEqual(self.commands, [4])

    def test_dpi(self):
        self.boot(dpi=True)
        self.assertEqual(len(self.sources), 3)
        self.assertEqual(len(set(self.sources)), 2)
        self.assertEqual(self.levels, [168, 346, 240])
        self.assertTrue(self.freed)
        self.assertEqual(len(self.frames), 3)

    def test_underrun_stops_scan_before_free(self):
        self.boot(dpi=True, fault="underrun")
        self.assertEqual(self.levels, [168])
        self.assertEqual(self.restarts, 1)
        self.assertTrue(self.freed)


if __name__ == "__main__":
    unittest.main()
