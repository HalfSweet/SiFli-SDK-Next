"""Run the compiled application with modeled peripheral registers and IRQ side effects."""

import binascii
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

RAM, RCC, GPIO = 0x20000000, 0x50000000, 0x500A0000
EFUSEC = 1 << 11  # The only ENR1 gate that stays on.


class Crc:
    """Drive CRC1 from register writes and inject overflow and hung transfers."""

    def __init__(self):
        self.regs = {}
        self.chunks = []
        self.data = bytearray()

    def write(self, cpu, offset, size, value, _):
        self.regs[offset] = value
        if offset == 8 and value & 1:
            self.regs[8] &= ~1
            self.data.clear()
            self.chunks.append([])
        if offset == 0:
            n = ((self.regs[8] >> 1) & 3) + 1
            self.chunks[-1].append(n)
            self.data.extend(value.to_bytes(n, "little"))
            self.regs[4] = {4: 2, 5: 0}.get(len(self.chunks), 1)

    def read(self, cpu, offset, size, _):
        if offset:
            return self.regs.get(offset, 0)
        profile = self.regs[8] & ~6, self.regs[16], self.regs[20]
        if profile == (0xA0, 0xFFFFFFFF, 0x04C11DB7):
            return binascii.crc32(self.data) ^ 0xFFFFFFFF
        if profile == (8, 0xFFFF, 0x1021):
            return binascii.crc_hqx(self.data, 0xFFFF)
        if profile == (16, 0, 7) and self.data == b"123456789":
            return 0xF4
        raise AssertionError(profile)


class Watchdog:
    def __init__(self, series):
        self.active = 4 if series == "sf32lb57" else 2
        self.busy = 16 if series == "sf32lb57" else 0
        self.regs = {
            0: 0,
            8: 0x1FF2 if series == "sf32lb57" else 0x12,
            20: self.active,
            24: 1 << 31,
            28: 10,
        }
        self.commands = []

    def read(self, cpu, offset, size, _):
        value = self.regs[offset]
        if offset == 24:  # Write-protected until the first check.
            self.regs[offset] = 0
        elif offset == 28:
            self.regs[offset] &= ~16
        return value

    def write(self, cpu, offset, size, value, _):
        if offset == 12:
            if self.regs[28] & 16:
                raise AssertionError("command issued while busy")
            self.commands.append(value)
            self.regs[28] |= self.busy
            if len(self.commands) != 4:  # The first close has no effect.
                self.regs[20] = self.active if value == 0x76 else 0
        elif offset in (0, 8):
            self.regs[offset] = value
        else:
            raise AssertionError((offset, value))


class Timer:
    def __init__(self):
        self.regs = {}
        self.starts = []

    def read(self, cpu, offset, size, _):
        return self.regs.get(offset, 0)

    def write(self, cpu, offset, size, value, _):
        if offset == 16:
            value &= self.regs.get(offset, 0)  # Status bits clear by writing zero.
        self.regs[offset] = value
        if offset == 0 and value & 1:
            self.starts.append(self.regs.copy())
            self.regs[36] = 123
            if value & 8:  # Simulate immediate one-shot expiration.
                self.regs[0] &= ~1
                self.regs[16] = 1


class ExtDma:
    def __init__(self, test, cpu):
        self.test = test
        self.jobs = []
        self.regs = {0: 0, 8: 0, 12: 0, 32: 1}
        cpu.mmio_map(0x50001000, 4096, self.read, None, self.write, None)

    def read(self, cpu, offset, size, _):
        return self.regs[offset]

    def write(self, cpu, offset, size, value, _):
        self.regs[offset] = value
        if offset == 4 and value & 1:
            self.regs[0] = 0
        if offset != 8 or not value & 1:
            return
        src, dst, words = self.regs[16], self.regs[20], self.regs[12]
        self.test.assertEqual(self.regs[32] & 1, 0)
        self.test.assertEqual(value & 0xF40, 0xA40)
        self.jobs.append((words, bool(value & 0x80), bool(value & 2)))
        status = {3: 10, 4: 0, 5: 0, 6: 16}.get(len(self.jobs), 2)
        if status == 2:
            data = cpu.mem_read(src, 4 * words) if value & 0x80 else cpu.mem_read(src, 4) * words
            cpu.mem_write(dst, bytes(data))
        self.regs[0] = status


class Identity:
    """Model fresh W1C events and prohibit all fuse programming accesses."""

    def __init__(self, test, cpu, series, faults):
        self.test = test
        self.cpu = cpu
        self.nano = series == "sf32lb52"
        self.faults = faults
        self.fuse = {0: 2 if faults else 0, 4: 0x500, 8: 1}
        self.rng = {0: 0, 4: 0, 8: 0x4203, 12: 0x50007, 80: 0}
        self.seeds = self.blocks = self.reads = 0
        cpu.mmio_map(0x5000C000, 4096, self.read_fuse, None, self.write_fuse, None)
        cpu.mmio_map(0x5000F000, 4096, self.read_random, None, self.write_random, None)
        if self.nano:
            cpu.mem_map(0x500CA000, 4096)
            cpu.mem_write(0x500CA094, struct.pack("<I", 0x109))

    def read_fuse(self, cpu, offset, size, _):
        if offset in (48, 52, 56, 60):
            return int.from_bytes(bytes(range(offset - 32, offset - 28)), "little")
        return self.fuse[offset]

    def write_fuse(self, cpu, offset, size, value, _):
        self.test.assertIn(offset, (0, 4, 8) if self.nano else (0, 8))
        if offset == 8:
            self.fuse[8] &= ~value
        elif offset == 4:
            self.fuse[4] = value
        else:
            self.test.assertIn(value, (0, 1))  # UID read only, no PGM bit
            self.fuse[0] = 0
            if value:
                self.test.assertEqual(self.fuse[8], 0)
                self.reads += 1
                if self.nano:
                    self.test.assertEqual(cpu.mem_read(0x500CA094, 4), struct.pack("<I", 0x10E))
                    self.test.assertEqual(self.fuse[4], 0x500 + (7 if self.faults else 25))
                if not self.faults or self.reads > 1:
                    self.fuse[8] = 1

    def read_random(self, cpu, offset, size, _):
        if 48 <= offset < 80:
            self.test.assertEqual(self.rng[0], 16)
            start = 32 * (self.blocks - 1) + offset - 48
            return int.from_bytes(bytes(range(start, start + 4)), "little")
        return self.rng[offset]

    def write_random(self, cpu, offset, size, value, _):
        self.test.assertIn(offset, (0, 8, 12))
        if offset == 12:
            self.rng[offset] = (value & 0x70000) | (self.rng[offset] & ~value & 7)
            return
        stopped = self.rng[0] & 12
        self.rng[offset] = value
        if offset:
            return
        if value in (1, 2):
            self.test.assertFalse(stopped, "A start does not work while a stop bit is set")
        if value == 1:
            self.test.assertEqual((self.rng[8], self.rng[12]), (0x4201, 0x70000))
            self.seeds += 1
            if not self.faults or self.seeds > 1:
                self.rng[4] = 2
                self.rng[12] |= 1
        elif value == 2:
            self.test.assertEqual(self.rng[12] & 2, 0)
            self.blocks += 1
            self.rng[4] |= 8
            self.rng[12] |= 6 if self.faults and self.blocks == 2 else 2
        elif value & 8:
            self.rng[4] &= 0 if value & 4 else 2

    def check(self):
        self.test.assertEqual(self.fuse[4], 0x500)
        if self.nano:
            self.test.assertEqual(self.cpu.mem_read(0x500CA094, 4), struct.pack("<I", 0x109))
        self.test.assertEqual(int.from_bytes(self.cpu.mem_read(RCC + 8, 4), "little"), EFUSEC)
        self.test.assertEqual(
            (self.reads, self.seeds, self.blocks), (2, 3, 4) if self.faults else (1, 1, 1)
        )


class PeripheralsTest(unittest.TestCase):
    def test_both_series(self):
        for series in ("sf32lb52", "sf32lb57"):
            with self.subTest(series=series):
                self.boot(series)

    @staticmethod
    def machine(product):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/{product}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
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
        cpu.mem_map(RCC, 4096)

        def clear_enable(core, _access, addr, _size, value, _data):
            iser = addr - 0x80
            current = int.from_bytes(core.mem_read(iser, 4), "little")
            core.mem_write(iser, struct.pack("<I", current & ~value))

        def gate(core, _access, addr, _size, value, _data):
            enr = RCC + 8 + (addr & 4)
            current = int.from_bytes(core.mem_read(enr, 4), "little")
            current = current | value if addr < RCC + 24 else current & ~value
            core.mem_write(enr, struct.pack("<I", current))

        cpu.hook_add(UC_HOOK_MEM_WRITE, clear_enable, begin=0xE000E180, end=0xE000E19F)
        cpu.hook_add(UC_HOOK_MEM_WRITE, gate, begin=RCC + 16, end=RCC + 31)

        def run():
            sp, pc = struct.unpack_from("<II", image)
            cpu.reg_write(UC_ARM_REG_SP, sp)
            cpu.emu_start(pc, 0, timeout=2_000_000, count=8_000_000)
            status = int.from_bytes(cpu.mem_read(result, 4), "little")
            if status:
                raise AssertionError(f"{product} firmware returned {status}")

        return cpu, run

    def test_nano_identity(self):
        cpu, run = self.machine("examples/nano_identity")
        identity = Identity(self, cpu, "sf32lb52", False)
        run()
        identity.check()

    def test_nano_pwm(self):
        cpu, run = self.machine("examples/nano_pwm")
        timer = Timer()
        cpu.mmio_map(0x50090000, 4096, timer.read, None, timer.write, None)
        for addr in (0x50003000, 0x5000B000, 0x500CB000):
            cpu.mem_map(addr, 4096)
        pad, pinr, systick = 0x500030D8, 0x5000B064, 0xE000E010
        cpu.mem_write(pad, struct.pack("<I", 0x40))
        duty = []

        def tick(core, *_):
            self.assertEqual(int.from_bytes(core.mem_read(pad, 4), "little"), 5)
            self.assertEqual(int.from_bytes(core.mem_read(pinr, 4), "little"), 41)
            self.assertTrue(timer.regs[0] & 1 and timer.regs[32] & 1)
            duty.append(timer.regs[52])
            core.mem_write(systick, struct.pack("<I", 5 | (1 << 16)))

        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=systick, end=systick)
        run()
        self.assertEqual(duty, [250] * 500 + [750] * 500)
        self.assertEqual(cpu.mem_read(pad, 4), struct.pack("<I", 0x40))
        self.assertEqual((timer.regs[40], timer.regs[44], timer.regs[32]), (47, 999, 0))

    def boot(self, series):
        cpu, run = self.machine(f"tests/peripherals/{series}")
        cpu.mem_write(RCC + 0x24, struct.pack("<I", 2 << 8))  # PCLK1 = HCLK / 4
        if series == "sf32lb52":
            engine = ExtDma(self, cpu)
        identity = Identity(self, cpu, series, True)
        wdt = Watchdog(series)
        # Deliberately leave the other subsystem's watchdog unmapped.
        watchdog = 0x50094000 if series == "sf32lb52" else 0x500CC000
        cpu.mmio_map(watchdog, 4096, wdt.read, None, wdt.write, None)
        first, second = Timer(), Timer()
        cpu.mmio_map(0x50090000, 4096, first.read, None, first.write, None)
        cpu.mmio_map(0x500B0000, 4096, second.read, None, second.write, None)
        crc = Crc()
        cpu.mmio_map(0x50048000, 4096, crc.read, None, crc.write, None)
        # Each GPIO bank exposes data, enable, type and polarity W1S/W1C aliases.
        banks = [{0: 0}, {0: 1 << 10}]
        if series == "sf32lb52":
            banks[1][0x50] = 1 << 9  # Another domain watches line 41.
        extended = set()

        def read(_core, offset, size, _data):
            bank, reg = divmod(offset, 128)
            return banks[bank].get(reg, 0)

        def write(_core, offset, size, value, _data):
            self.assertEqual(size, 4)
            bank, reg = divmod(offset, 128)
            state = banks[bank]
            self.assertEqual(value, 1 << (10 if bank else 3))
            if reg in (0x58, 0x5C):
                self.assertEqual(series, "sf32lb52")
                extended.add(offset)
            elif reg == 0x4C:
                state[reg] = state.get(reg, 0) & ~value
            else:
                target = next(r for r in (4, 16, 28, 40, 52, 64) if reg - r in (4, 8))
                old = state.get(target, 0)
                state[target] = old | value if reg == target + 4 else old & ~value
                if reg == 0x20:
                    state[0x4C] = value | 1  # A latched event on a masked line too.

        cpu.mmio_map(GPIO, 4096, read, None, write, None)
        run()
        identity.check()
        if series == "sf32lb52":
            self.assertEqual(
                engine.jobs,
                [(4, True, False), (6, False, True), (4, True, True), (6, False, True)]
                + [(6, False, False)] * 3,
            )
        self.assertEqual(wdt.commands, [0x34, 0x76, 0x76, 0x34, 0x34])
        self.assertEqual((wdt.regs[0], wdt.regs[8], wdt.regs[28]), (32768, 2, 10))
        self.assertEqual([r[32] for r in first.starts], [0x1001, 1])
        self.assertEqual([r[52] for r in first.starts], [250, 750])
        self.assertEqual([r[64] for r in first.starts], [1000, 0])
        self.assertEqual(first.starts[0][24], 0x68 << 16)  # PWM1 with preload on CH1
        self.assertEqual(first.starts[0][28], 0x68 << 24)  # CH4
        self.assertEqual((first.regs[40], first.regs[44]), (11, 999))
        self.assertEqual(second.regs[40], 23 if series == "sf32lb52" else 47)
        self.assertEqual([r[12] for r in second.starts], [1, 1])
        self.assertEqual((first.regs[0], first.regs[32], second.regs[12]), (0x84, 0, 0))
        self.assertEqual(crc.chunks, [[4, 4, 1]] * 3 + [[2], [3], [3]])
        self.assertEqual(extended, {0x58, 0x5C, 0xD8, 0xDC} if series == "sf32lb52" else set())
        for bank, mask, falling in ((banks[0], 8, 0), (banks[1], 1024, 1024)):
            self.assertEqual((bank[40], bank[52], bank[64]), (mask, mask, falling))
            self.assertEqual((bank[28], bank[0x4C]), (0, 1))


if __name__ == "__main__":
    unittest.main()
