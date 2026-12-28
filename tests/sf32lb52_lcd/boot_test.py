"""Run the SF32LB52 BL2 from the state that the boot ROM leaves, up to the application."""

import os
import struct
import unittest
from pathlib import Path

from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_CODE,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import UC_ARM_REG_MSP, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

NOR, BL, APP, BL_RAM = 0x12000000, 0x12010000, 0x12020000, 0x20020000
RCC_CSR, AON_ACR, UART_ISR, UART_TDR = 0x50000020, 0x500C0010, 0x5008401C, 0x50084028
RCC_DLL2CR, CFG_CAU2_CR, MPI2_PSCLR = 0x50000030, 0x5000B094, 0x5004200C
HXT48_RDY = 1 << 31


def artifact(name):
    key = f"{os.environ['TEST_WORKSPACE']}/tests/sf32lb52_lcd/{name}"
    return Path(runfiles.Create().Rlocation(key)).read_bytes()


class BootTest(unittest.TestCase):
    def start(self, acr):
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(NOR, 0x40000)
        cpu.mem_map(0x20000000, 0x80000)
        for start, size in (
            (0x50000000, 0x10000),
            (0x50042000, 0x1000),
            (0x50084000, 0x1000),
            (0x500C0000, 0x10000),
            (0xE000E000, 0x1000),
        ):
            cpu.mem_map(start, size)
        for address, name in ((NOR, "ftab"), (BL, "bootloader"), (APP, "app")):
            cpu.mem_write(address, artifact(name + ".bin"))
        bl = artifact("bootloader.bin")
        cpu.mem_write(BL_RAM, bl)
        # HRC48 clocks the CPU and HXT48 the peripherals.
        cpu.mem_write(RCC_CSR, struct.pack("<I", 0x1000))
        cpu.mem_write(AON_ACR, struct.pack("<I", acr))
        cpu.mem_write(UART_ISR, struct.pack("<I", 0xC0))
        # READY says nothing about the output of the DLL, see clock/sf32lb52.c.
        cpu.mem_write(RCC_DLL2CR, struct.pack("<I", 0x8001FA40))
        log, handoff = bytearray(), []
        cpu.hook_add(
            UC_HOOK_MEM_WRITE,
            lambda c, o, a, s, v, u: log.append(v),
            begin=UART_TDR,
            end=UART_TDR,
        )

        def enter_app(c, address, size, user):
            registers = (RCC_CSR, CFG_CAU2_CR, MPI2_PSCLR)
            words = [struct.unpack("<I", c.mem_read(r, 4))[0] for r in registers]
            handoff.append((c.reg_read(UC_ARM_REG_MSP), *words))
            c.emu_stop()

        stack, entry = struct.unpack_from("<II", artifact("app.bin"))
        cpu.hook_add(UC_HOOK_CODE, enter_app, begin=entry & ~1, end=entry & ~1)
        bl_stack, bl_entry = struct.unpack_from("<II", bl)
        cpu.reg_write(UC_ARM_REG_SP, bl_stack)
        cpu.emu_start(bl_entry, 0, timeout=10_000_000, count=3_000_000)
        return stack, handoff, log

    def test_application_starts_on_the_crystal(self):
        stack, handoff, log = self.start(HXT48_RDY)
        # The CPU runs from HXT48 and the NOR from DLL2 / 4, whose bandgap is on.
        self.assertEqual(handoff, [(stack, 0x1081, 3, 4)])
        self.assertNotIn(b"INVALID", log)

    def test_dead_crystal_stops_in_bl2(self):
        _, handoff, log = self.start(0)
        self.assertEqual(handoff, [])
        self.assertIn(b"BL2 INVALID APP", log)


if __name__ == "__main__":
    unittest.main()
