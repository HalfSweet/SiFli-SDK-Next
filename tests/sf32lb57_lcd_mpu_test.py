"""Execute the two linked cache policies with simulated Cortex-M33 registers."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

CCR, MPU = 0xE000ED14, 0xE000ED90
CTRL, RNR, RBAR, RLAR, MAIR = MPU + 4, MPU + 8, MPU + 12, MPU + 16, MPU + 48
ICACHE, DCACHE = 1 << 17, 1 << 16
# SRAM remains executable, read/write, outer shareable and uncached.
SRAM = [(0x20000012, 0x2027FFE1), (0x20400012, 0x20413FE1)]


class MpuFirmwareTest(unittest.TestCase):
    def boot(self, product, *, group="examples", slots=12, ctrl=0, ccr=0, dcache=True):
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(0xE000E000, 0x1000)
        cpu.mem_map(0x20000000, 0x80000)
        cpu.mem_map(0x12020000, 0x10000)
        key = f"{os.environ['TEST_WORKSPACE']}/{group}/{product}/firmware_app.elf"
        with Path(runfiles.Create().Rlocation(key)).open("rb") as f:
            elf = ELFFile(f)
            addr = {
                s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
            }
            for name in (".text", ".data"):
                section = elf.get_section_by_name(name)
                cpu.mem_write(section["sh_addr"], section.data())
        cpu.mem_write(MPU, struct.pack("<II", slots << 8, ctrl))
        cpu.mem_write(CCR, struct.pack("<I", ccr))
        cpu.mem_write(addr["sf_mpu_dcache"], bytes([dcache]))

        def read(reg):
            return int.from_bytes(cpu.mem_read(reg, 4), "little")

        writes = []

        def record(cpu, access, reg, size, value, user):
            if reg == RLAR and value & 1:
                self.assertEqual(read(RNR), len(writes))
                writes.append((read(RBAR), value))

        cpu.hook_add(UC_HOOK_MEM_WRITE, record, begin=RLAR, end=RLAR)
        stop = 0x20000000
        for _ in range(2):  # Idempotent startup emits the map just once.
            cpu.reg_write(UC_ARM_REG_SP, addr["__StackTop"])
            cpu.reg_write(UC_ARM_REG_LR, stop | 1)
            cpu.emu_start(addr["sf_mpu_init"], stop, count=50000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), stop)
            if not cpu.reg_read(UC_ARM_REG_R0):
                self.assertEqual((read(CTRL), read(CCR), read(MAIR)), (ctrl, ccr, 0))
                return writes
        self.assertEqual(read(CTRL), 5)
        self.assertEqual(read(MAIR) & 0xFFFFFF, 0x227744)
        xip = addr["__Vectors"] == 0x12020000
        expected = ccr | (ICACHE if xip else 0) | (DCACHE if dcache else 0)
        self.assertEqual(read(CCR) & (ICACHE | DCACHE), expected)
        return writes

    def test_external_map(self):
        # Private write-back followed by uncached shareable DMA. Both are XN.
        regions = SRAM + [(0x60000003, 0x60EFFFE3), (0x60F00013, 0x60FFFFE1)]
        self.assertEqual(self.boot("sf32lb57_lcd_psram", group="tests/sram"), regions)
        self.assertEqual(self.boot("sf32lb57_lcd_psram"), [(0x12000006, 0x12FFFFE5)] + regions)

    def test_bootloader_icache_and_xip_read_only(self):
        for data in (True, False):
            with self.subTest(dcache=data):
                self.assertEqual(
                    self.boot("sf32lb57_lcd_coremark", ccr=ICACHE, dcache=data),
                    [(0x12000006, 0x12FFFFE5)] + SRAM,
                )

    def test_reject_before_reprogramming(self):
        for state in ({"slots": 3}, {"ctrl": 5}, {"ccr": DCACHE}, {"dcache": False}):
            with self.subTest(state=state):
                self.assertEqual(self.boot("sf32lb57_lcd_psram", **state), [])


if __name__ == "__main__":
    unittest.main()
