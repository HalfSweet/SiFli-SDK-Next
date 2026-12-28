"""Execute the same HCPU timer application on the SF32LB52 and SF32LB57."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_BLOCK,
    UC_HOOK_CODE,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

NOR, RAM, RCC, AON = 0x12000000, 0x20000000, 0x50000000, 0x500C0000
BTIM1, BTIM2 = 0x50092000, 0x500B1000


class Basic:
    def __init__(self):
        self.regs = {}
        self.starts = []

    def read(self, _cpu, offset, _size, _data):
        return self.regs.get(offset, 0)

    def write(self, _cpu, offset, _size, value, _data):
        if offset in (24, 28, 32):
            raise AssertionError("BTIM has no PWM registers")
        if offset == 16:
            value &= self.regs.get(offset, 0)
        self.regs[offset] = value
        if offset == 0 and value & 1:
            self.starts.append(self.regs.copy())
            self.regs[36] = 0xFEDCBA98
            self.regs[16] = 1
            if value & 8:
                self.regs[0] &= ~1


class LowPower:
    def __init__(self, faults=False):
        self.regs = {}
        self.faults = faults
        self.starts = []
        self.reset_reads = self.samples = 0

    def read(self, _cpu, offset, _size, _data):
        if self.faults and offset == 8 and not self.regs:
            self.regs[8] = 0
            return 1 << 9  # An inherited wake request.
        if offset == 16 and self.regs.get(16, 0) & 8:
            self.reset_reads += 1
            if not self.faults or self.reset_reads > 131072:
                self.regs[16] &= ~8
        if offset == 28 and self.faults:
            self.samples += 1
            return self.samples if self.samples < 35 else 0xABC123
        return self.regs.get(offset, 0)

    def write(self, _cpu, offset, _size, value, _data):
        if offset == 4:
            self.regs[0] = self.regs.get(0, 0) & ~value  # W1C
        if offset == 16 and value & 6:
            if not value & 1 or self.regs[16] & 8:
                raise AssertionError("start before counter is ready")
            self.starts.append((value, self.regs.copy()))
            self.regs[0] |= 2
            value &= ~6
        self.regs[offset] = value


class Calendar:
    def __init__(self, series):
        self.ready = 1 << 30 if series == "sf32lb57" else 0
        self.regs = {0: 0, 4: 0x260001, 8: 1 << 16, 12: 1 | 8 | 128, 16: 0x80000100}
        self.requests = self.cancels = self.pairs = self.syncs = 0
        self.latched = False
        self.writes = []
        self.dates = []

    def read(self, _cpu, offset, _size, _data):
        value = self.regs[offset]
        if offset == 12:
            self.regs[12] |= 256  # Cold until the first INITS check.
        return value

    def write(self, _cpu, offset, _size, value, _data):
        if self.pairs < 3:
            raise AssertionError("opening and reading must not change the RTC")
        if offset in (0, 4, 16):
            if not self.regs[12] & 512:
                raise AssertionError("write outside acknowledged init mode")
            self.writes.append(offset)
            if offset == 4:
                self.dates.append(value)
        elif offset == 12:
            # A timestamp races the IRQ acknowledgement, then a second
            # timestamp overflows the latch during alarm cancellation.
            status = self.regs[12]
            if status & 2 and not value & 2:
                status |= 32 if self.cancels else 16
            w0c = 2 | 8 | 16 | 32 | 128
            value = (status & ~(w0c | 1024)) | (status & value & w0c) | (value & 1024)
            if value & 1024:
                self.requests += 1
                if self.requests > 1:
                    value |= 512
            elif self.regs[12] & 1024:
                value &= ~512
                value |= 128
            elif not value & 128:
                self.syncs += 1
                if self.syncs > 1:
                    value |= 128
        elif offset == 8:
            if value & 256:
                self.regs[12] = (self.regs[12] & ~1) | 2
            elif self.regs[8] & 256 or not self.regs[12] & 1:
                self.cancels += 1
                if self.cancels > 1:
                    self.regs[12] |= 1
        elif offset not in (24, 28):
            raise AssertionError(f"unrelated RTC register {offset} changed")
        self.regs[offset] = value

    def shadow(self, _cpu, offset, _size, _data):
        if offset == 20:
            if self.latched:
                raise AssertionError("a time read needs a matching date read")
            self.latched = True
            self.pairs += 1
            if self.pairs == 1:
                return 0x1A << 11  # Invalid BCD.
            if self.pairs == 2:
                return (0x23 << 25) | (0x59 << 18) | (0x59 << 11)
            return self.regs[0]
        if offset == 24:
            if self.latched:
                self.latched = False
                if self.pairs == 2:
                    return self.ready | (1 << 31)
            return self.ready | (self.regs[4] if self.writes else 0x261201)
        raise AssertionError(offset)

    def clear_sync(self, _cpu, offset, _size, value, _data):
        if offset != 24 or value & self.ready:
            raise AssertionError("unexpected shadow write")


def machine(product, xip=False):
    files = runfiles.Create()
    key = f"{os.environ['TEST_WORKSPACE']}/{product}/firmware"
    binary = f"{os.environ['TEST_WORKSPACE']}/{product}/app.bin" if xip else key + ".bin"
    image = Path(files.Rlocation(binary)).read_bytes()
    with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
        elf = ELFFile(stream)
        vectors = elf.get_section_by_name(".text")["sh_addr"]
        symbols = elf.get_section_by_name(".symtab")
        addresses = {s.name: s["st_value"] for s in symbols.iter_symbols()}
        status = symbols.get_symbol_by_name("sf_exit_status")[0]["st_value"]
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
    cpu.mem_map(RAM, 0x80000)
    cpu.mem_write(RAM, b"\xa5" * 0x80000)
    if xip:
        cpu.mem_map(NOR, 0x100000)
    cpu.mem_write(vectors, image)
    cpu.mem_map(0xE000E000, 4096)
    cpu.mem_map(RCC, 4096)

    def alias(core, _access, address, _size, value, _data):
        target = RCC + 8 if address < 0xE000E000 else address - 0x80
        old = int.from_bytes(core.mem_read(target, 4), "little")
        new = old | value if address == RCC + 0x10 else old & ~value
        core.mem_write(target, struct.pack("<I", new))

    for start, end in ((RCC + 16, RCC + 16), (RCC + 24, RCC + 24), (0xE000E180, 0xE000E19F)):
        cpu.hook_add(UC_HOOK_MEM_WRITE, alias, begin=start, end=end)

    def run():
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=3000000, count=5000000)
        result = int.from_bytes(cpu.mem_read(status, 4), "little")
        if result:
            raise AssertionError(f"{product} returned {result}")

    return cpu, run, addresses


class TimekeepingTest(unittest.TestCase):
    def test_both_series(self):
        for series in ("sf32lb52", "sf32lb57"):
            with self.subTest(series=series):
                self.boot(series)

    def test_example(self):
        cpu, run, symbols = machine("examples/nano_timekeeping")
        slow, basic = LowPower(), Basic()
        cpu.mmio_map(0x500C1000, 4096, slow.read, None, slow.write, None)
        cpu.mmio_map(BTIM2, 4096, basic.read, None, basic.write, None)
        clock = Calendar("sf32lb52")
        cpu.mmio_map(0x500CB000, 4096, clock.read, None, clock.write, None)
        systick = 0xE000E010

        def tick(core, *_):
            basic.regs[36] = (basic.regs[36] + 1000) & 0xFFFFFFFF
            slow.regs[28] = slow.regs.get(28, 0) + 10
            core.mem_write(systick, struct.pack("<I", 5 | (1 << 16)))

        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=systick, end=systick)
        run()
        for key, value in [
            ("elapsed_us", 100000),
            ("low_power_ticks", 1000),
            ("calendar_status", 2),
        ]:
            self.assertEqual(cpu.mem_read(symbols[key], 4), struct.pack("<I", value))
        self.assertEqual((basic.regs[0], slow.regs[16]), (0x84, 0))

    def test_light_sleep(self):
        """The clock sequence never uses NOR and undoes itself. A hold prevents it."""
        for held in (False, True):
            with self.subTest(held=held):
                self.sleep(held)

    def sleep(self, held):
        cpu, run, symbols = machine("examples/light_sleep", xip=True)
        slow, basic = LowPower(), Basic()

        def count(core, offset, size, value, data):
            slow.write(core, offset, size, value, data)
            if offset == 16:
                slow.regs[0] = slow.regs[28] = 0  # Overflow only while asleep.

        cpu.mmio_map(0x500C1000, 4096, slow.read, None, count, None)
        cpu.mmio_map(BTIM2, 4096, basic.read, None, basic.write, None)
        cpu.mem_map(0x500CA000, 4096)
        cpu.mem_map(0x50041000, 8192)

        def word(address, value=None):
            if value is None:
                return int.from_bytes(cpu.mem_read(address, 4), "little")
            return cpu.mem_write(address, struct.pack("<I", value))

        # HCLK on DLL1 with NOR on DLL2, as after sf_clock_set_hclk in an XIP image.
        before = {RCC + 32: 3 | 2 << 6, RCC + 44: 1 << 31 | 0x25, RCC + 48: 1 << 31 | 0x35}
        for address, value in before.items():
            word(address, value)
        word(RCC + 12, 6)  # MPI1 and MPI2 clock gates.
        aon = {0: 0, 8: 1 << 31 | 2, 24: 0, 28: 0, 36: 16}  # PMR, ACR, WER, WSR, ISSR.
        modes = []

        def aon_write(_cpu, offset, _size, value, _data):
            if offset == 0:
                modes.append(value)
            if offset == 32:  # WCR clears WSR.
                aon[28] &= ~value
            elif offset == 8:
                aon[8] = aon[8] & 1 << 31 | value & 3 | (value & 1) << 30
            else:
                aon[offset] = value

        cpu.mmio_map(AON, 4096, lambda _c, offset, *_: aon[offset], None, aon_write, None)

        nor = bytes(cpu.mem_read(NOR, 0x100000))

        def lock(core, _access, address, _size, _value, _data):
            word(address, word(address) & 0x7FFFFFFF | (word(address) & 1) << 31)
            if address == RCC + 48 and word(address) & 1:
                core.mem_write(NOR, nor)

        def stop(core, _access, _address, _size, value, _data):
            if not value & 1:  # A literal in NOR reads as ones until DLL2 locks.
                core.mem_write(NOR, b"\xff" * len(nor))

        cpu.hook_add(UC_HOOK_MEM_READ, lock, begin=RCC + 44, end=RCC + 48)
        cpu.hook_add(UC_HOOK_MEM_WRITE, stop, begin=RCC + 48, end=RCC + 48)

        def fetch(_core, address, *_):
            self.assertTrue(word(RCC + 48) & 1, f"{address:#x} executes with NOR stopped")

        cpu.hook_add(UC_HOOK_BLOCK, fetch, begin=NOR, end=NOR + 0xFFFFF)

        def step(core, address, *_):
            if core.mem_read(address, 2) != b"\x30\xbf":  # WFI
                return
            self.assertEqual((aon[0], aon[24], aon[36]), (1, 1 << 19, 0))
            self.assertFalse(word(RCC + 32) & 3 or (word(RCC + 44) | word(RCC + 48)) & 1)
            self.assertEqual([word(0xE000E100 + 4 * i) for i in range(8)], [1] + [0] * 7)
            self.assertEqual((slow.regs[8], slow.regs[24]), (1 << 9, 4999))
            slow.regs[0] = slow.regs.get(0, 0) | 2 | 1 << 8  # Overflow and its wake flag.
            slow.regs[28] = 3
            aon[28] |= 1 << 19
            core.reg_write(UC_ARM_REG_PC, address + 2 | 1)

        cpu.hook_add(UC_HOOK_CODE, step, begin=RAM, end=RAM + 0xFFF)
        systick = 0xE000E010

        def tick(core, *_):
            basic.regs[36] = (basic.regs[36] + 1000) & 0xFFFFFFFF
            slow.regs[28] = slow.regs.get(28, 0) + 10
            word(systick, 5 | 1 << 16)

        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=systick, end=systick)
        if held:
            main = symbols["sf_app_main"] & ~1
            cpu.hook_add(UC_HOOK_CODE, lambda *_: word(symbols["holds"], 1), begin=main, end=main)
            with self.assertRaisesRegex(AssertionError, "returned 3"):  # SF_ERR_BUSY
                run()
            self.assertEqual(modes, [])
        else:
            run()
            self.assertEqual(modes, [1, 0])
            self.assertEqual(word(symbols["lpclk_hz"]), 10000)
            self.assertEqual((word(symbols["sleep_sources"]), word(symbols["sleep_ms"])), (1, 500))
        self.assertEqual({address: word(address) for address in before}, before)
        self.assertEqual((aon[8] & 3, aon[24], aon[28], aon[36]), (2, 0, 0, 16))
        self.assertEqual((slow.regs[8], slow.regs[16]), (0, 0))

    def boot(self, series):
        cpu, run, _ = machine(f"tests/timekeeping/{series}")
        # BTIM1 runs on PCLK1 at HCLK / 4.
        cpu.mem_write(RCC + 36, struct.pack("<I", 2 << 8))
        first, second = Basic(), Basic()
        cpu.mmio_map(BTIM1, 4096, first.read, None, first.write, None)
        cpu.mmio_map(BTIM2, 4096, second.read, None, second.write, None)
        lp1, lp2 = LowPower(faults=True), LowPower()
        cpu.mmio_map(0x500C1000, 4096, lp1.read, None, lp1.write, None)
        cpu.mmio_map(0x500C2000, 4096, lp2.read, None, lp2.write, None)
        clock = Calendar(series)
        cpu.mmio_map(0x500CB000, 4096, clock.read, None, clock.write, None)
        cpu.mmio_map(0x5000B000, 4096, clock.shadow, None, clock.clear_sync, None)
        run()
        self.assertEqual(len(lp1.starts), 1)
        self.assertEqual(lp1.starts[0][0], 5)
        self.assertEqual((lp1.regs[12], lp1.regs[24]), (7 << 9, 0xFFFFFF))
        self.assertEqual((lp2.regs[12], lp2.regs[24]), (0x220, 128))
        self.assertEqual([(v, r[8]) for v, r in lp2.starts], [(3, 2)] * 3)
        self.assertEqual((lp1.regs[16], lp2.regs[16], lp2.regs[8]), (0, 0, 0))
        self.assertFalse(clock.latched)
        self.assertEqual(clock.requests, 4)
        self.assertEqual(clock.dates, [0x248229] * 3)  # 2024-02-29, Thursday.
        self.assertEqual(clock.regs[0], (0x23 << 25) | (0x59 << 18) | (0x58 << 11))
        self.assertEqual(clock.regs[8], 1 << 16)
        # Inherited wakeup flag and concurrent timestamp events survive.
        self.assertEqual(clock.regs[12], 1 | 8 | 16 | 32 | 128 | 256)
        self.assertEqual(clock.regs[16], (38 << 24) | (4608 << 10) | 256)
        self.assertEqual(clock.writes.count(16), 6)  # Only explicit clock configurations.
        self.assertEqual(clock.regs[24], (0x21 << 25) | (0x47 << 18) | (0x39 << 11))
        self.assertEqual(clock.regs[28], 7 << 27)
        self.assertEqual(cpu.mem_read(RCC + 8, 4), bytes(4))
        self.assertEqual((first.regs[40], first.regs[44]), (11, 0xFFFFFFFF))
        self.assertEqual(second.regs[40], 23 if series == "sf32lb52" else 47)
        self.assertEqual([r[44] for r in second.starts], [99999] * 3 + [1, 1])
        self.assertEqual([r.get(12, 0) for r in second.starts], [1, 1, 1, 0, 0])
        self.assertEqual((first.regs[0], second.regs[0], second.regs[16]), (0x84, 0x8C, 0))


if __name__ == "__main__":
    unittest.main()
