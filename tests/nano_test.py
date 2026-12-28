"""Execute the Nano RAM image with minimal register semantics, without a board."""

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
from unicorn.arm_const import (
    UC_ARM_REG_IPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_R4,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

# Independent addresses from the SF32LB52x register map. Only the GPIO latch
# and SysTick COUNTFLAG are modeled. This does not model clocks or a pad voltage.
RAM = 0x20000000
DOR, DOSR, DOCR, DOESR = 0x500A0084, 0x500A0088, 0x500A008C, 0x500A0094
PA41, WAKE_PE, WAKE_PS = 0x500030D8, 0x500CB06C, 0x500CB070
SYSTICK = 0xE000E010
MASK = 1 << 9


class NanoTest(unittest.TestCase):
    def boot(self, product="nano", stuck_low=False):
        key = f"{os.environ['TEST_WORKSPACE']}/examples/{product}/firmware"
        files = runfiles.Create()
        firmware = Path(files.Rlocation(key + ".bin")).read_bytes()
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        for peripheral in (0x50000000, 0x50003000, 0x500A0000, 0x500CB000, 0xE000E000):
            cpu.mem_map(peripheral, 4096)

        def put(addr, value):
            cpu.mem_write(addr, struct.pack("<I", value))

        def get(addr):
            return int.from_bytes(cpu.mem_read(addr, 4), "little")

        ticks = 0
        writes = []

        def output(_cpu, _access, addr, _size, value, _context):
            writes.append((addr, value))
            if addr == DOSR and not stuck_low:
                put(DOR, get(DOR) | value)
            elif addr == DOESR:
                put(DOESR - 4, get(DOESR - 4) | value)
            elif addr == DOCR:
                put(DOR, get(DOR) & ~value)

        def tick(_cpu, _access, _addr, _size, _value, _context):
            nonlocal ticks
            ticks += 1
            put(SYSTICK, 5 | (1 << 16))

        cpu.hook_add(UC_HOOK_MEM_WRITE, output, begin=0x50000000, end=0x500CBFFF)
        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=SYSTICK, end=SYSTICK)
        cpu.mem_write(RAM, firmware)
        cpu.mem_write(RAM + 0x40000, b"\xa5" * 0x40000)
        for addr in (PA41, WAKE_PE, WAKE_PS):
            put(addr, 0xFFFFFFFF)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=500_000)
        self.assertEqual(cpu.mem_read(RAM + 0x7FC00, 0x400), b"\xa5" * 0x400)
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            status = "probe_result" if product == "direct" else "sf_exit_status"
            addr = symbols.get_symbol_by_name(status)[0]["st_value"]
        expected = (0xFFFFFFFF if stuck_low else 1) if product == "direct" else int(stuck_low)
        self.assertEqual(get(addr), expected)
        # Arm a low GPIO output before routing it to the header safely.
        self.assertLess(writes.index((DOCR, MASK)), writes.index((DOESR, MASK)))
        self.assertLess(writes.index((DOESR, MASK)), writes.index((PA41, 0xFFFFFFC0)))
        self.assertLess(writes.index((PA41, 0xFFFFFFC0)), writes.index((DOSR, MASK)))
        self.assertEqual(get(WAKE_PE), 0xFFFFDFFF)
        self.assertEqual(get(WAKE_PS), 0xFFFFDFFF)
        self.assertEqual(get(PA41), 0xFFFFFFC0)
        return get, writes, ticks

    @staticmethod
    def edges(writes):
        return [(addr, value) for addr, value in writes if addr in (DOSR, DOCR)][1:]

    def test_direct_silicon_entry(self):
        for stuck_low in (False, True):
            with self.subTest(stuck_low=stuck_low):
                get, writes, ticks = self.boot("direct", stuck_low)
                self.assertEqual(self.edges(writes), [(DOSR, MASK), (DOCR, MASK)])
                self.assertEqual(get(DOR), 0)
                self.assertEqual(ticks, 5)

    def test_pa41_push_pull(self):
        get, writes, ticks = self.boot()
        self.assertEqual(writes[0], (0x50000014, 1))
        self.assertIn((0x50000010, 4), writes)
        # Output disable, IRQ disable/clear (including EXT), polarity clear and latch low.
        self.assertEqual(
            writes[1:9],
            [
                (0x500A0080 + offset, MASK)
                for offset in (0x18, 0x24, 0x58, 0x4C, 0x5C, 0x3C, 0x48, 0x0C)
            ],
        )
        self.assertEqual(self.edges(writes), [(DOSR, MASK), (DOCR, MASK)] * 10)
        self.assertEqual(get(DOR), 0)
        self.assertEqual(get(SYSTICK + 4), 47999)
        self.assertEqual(ticks, 10000)

    def test_stuck_latch_stops_after_first_attempt(self):
        _, writes, ticks = self.boot(stuck_low=True)
        self.assertEqual(self.edges(writes), [(DOSR, MASK), (DOCR, MASK)])
        self.assertEqual(ticks, 0)

    def test_fault_record(self):
        key = f"{os.environ['TEST_WORKSPACE']}/examples/nano/firmware"
        files = runfiles.Create()
        firmware = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            table = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
        top = struct.unpack_from("<I", firmware)[0]
        self.assertEqual(symbols["sf_fault_record"], top)
        saved, frame = tuple(range(0x40, 0x48)), (1, 2, 3, 4, 12, RAM + 5, RAM + 8, 1 << 24)
        status = (0x8200, 0x40000000, 0, 0, 0x70000000)  # CFSR to BFAR, a precise bus fault.
        # An ordinary frame and one that leaves no room for C on the main stack.
        for sp in (top - 64, symbols["__StackLimit"] + 8):
            with self.subTest(sp=hex(sp)):
                cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
                cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
                cpu.mem_map(RAM, 0x80000)
                cpu.mem_map(0xE000E000, 4096)
                cpu.mem_write(RAM, firmware)
                cpu.mem_write(sp, struct.pack("<8I", *frame))
                cpu.mem_write(0xE000ED28, struct.pack("<5I", *status))
                for reg, value in enumerate(saved, UC_ARM_REG_R4):
                    cpu.reg_write(reg, value)
                cpu.reg_write(UC_ARM_REG_IPSR, 3)
                cpu.reg_write(UC_ARM_REG_SP, sp)
                cpu.reg_write(UC_ARM_REG_LR, 0xFFFFFFF9)
                cpu.emu_start(symbols["HardFault_Handler"] | 1, 0, count=5000)
                record = struct.unpack("<25I", cpu.mem_read(top, 100))
                self.assertEqual(record[:3], (0x544C4641, 3, 0xFFFFFFF9))
                self.assertEqual(record[3:7], (0x8200, 0x40000000, 0, 0x70000000))
                self.assertEqual(record[7], sp)
                self.assertEqual(record[8:24], saved + frame)
                self.assertEqual(cpu.mem_read(top + 100, 156), bytes(156))


if __name__ == "__main__":
    unittest.main()
