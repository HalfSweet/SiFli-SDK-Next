"""Execute the linked CoreMark port and real workloads with a synthetic cycle counter.

The simulated durations only exercise validation. Hardware supplies all benchmark scores.
"""

import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_CODE,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

DWT, DEMCR = 0xE0001000, 0xE000EDFC
CYCCNT = DWT + 4
HCLK = 240_000_000
SF_OK, SF_ERR_TIMEOUT, SF_ERR_IO = 0, 4, 5
CODE, DATA, STACK = 0x20010000, 0x20050000, 0x2007F800


class CoreMarkTest(unittest.TestCase):
    def setUp(self):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/sram/sf32lb57_lcd_coremark/firmware"
        plan = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())
        self.image = plan["images"]["app"]
        self.assertEqual(self.image["clock_hz"], 48_000_000)
        self.assertEqual(self.image["runtime"], "baremetal")
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(CODE, 0x70000)
        cpu.mem_map(DWT, 0x1000)
        cpu.mem_map(DEMCR & ~0xFFF, 0x1000)
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as f:
            elf = ELFFile(f)
            table = elf.get_section_by_name(".symtab")
            self.addr = {s.name: s["st_value"] for s in table.iter_symbols()}
            block = table.get_symbol_by_name("static_memblk")[0]
            self.assertEqual(block["st_size"], 2000)
            self.assertTrue(DATA <= block["st_value"] <= STACK - 2000)
            for name in (".text", ".data"):
                section = elf.get_section_by_name(name)
                cpu.mem_write(section["sh_addr"], section.data())

    def test_xip_workloads_and_sram_clock_switch(self):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/examples/sf32lb57_lcd_coremark/firmware"
        plan = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())
        app = plan["images"]["app"]
        self.assertTrue(app["xip"])
        self.assertEqual(app["code"]["origin"], 0x12020000)
        for image in ("app", "bootloader"):
            with Path(files.Rlocation(f"{key}_{image}.elf")).open("rb") as f:
                elf = ELFFile(f)
                self.assertTrue(elf.header.e_flags & 0x400)  # EF_ARM_ABI_FLOAT_HARD
                table = elf.get_section_by_name(".symtab")
                symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
                if image == "bootloader":
                    self.assertTrue(0x20020000 <= symbols["sf_clock_nor_start"] < 0x20030000)
                    continue
                self.assertNotIn("sf_clock_nor_start", symbols)
                for name in (
                    "coremark_main",
                    "core_bench_list",
                    "core_bench_matrix",
                    "core_bench_state",
                ):
                    self.assertTrue(0x12020000 <= symbols[name] < 0x12720000, name)
                ram = app["ram"]
                self.assertEqual((ram["origin"], ram["size"]), (0x20000000, 0x6FC00))
                self.assertTrue(
                    ram["origin"] <= symbols["static_memblk"] <= ram["origin"] + ram["size"] - 2000
                )

    def run_clock(self, *, s1=14, lock=True):
        cpu = self.cpu
        cpu.mem_map(0x50000000, 0x100000)
        csr, cfgr, dll = 0x50000020, 0x50000024, 0x5000002C
        efuse, pmuc = 0x5000C000, 0x500CA000

        def read(addr):
            return int.from_bytes(cpu.mem_read(addr, 4), "little")

        def write(addr, value):
            cpu.mem_write(addr, struct.pack("<I", value))

        write(csr, 0x1001)
        write(cfgr, 0x24101)
        write(dll, 0x0203FA40)
        write(0x500C0008, 0xC0000007)  # HXT48 ready
        write(efuse + 0x50, 0xA1)  # Factory S0 and buck trim
        write(efuse + 0x5C, s1 << 12)

        def ready(cpu, access, addr, size, value, arg):
            if read(dll) & 1:
                write(dll, read(dll) | (1 << 31))

        def check_order(cpu, access, addr, size, value, arg):
            if addr == efuse:
                self.assertIn(value, (4, 5))  # Only bank 1 read commands.
            if addr == csr and value & 3 == 3:
                self.assertTrue(read(pmuc + 0x6C) & (1 << 5))  # HXT48 DLL buffer
                self.assertEqual(read(pmuc + 0x90) & 0xF, s1)
                self.assertEqual(read(pmuc + 0x98) & 0x1F, 0xF)
                self.assertEqual(read(cfgr) & 0x77FF, 0x6101)
                self.assertEqual(read(dll) & 0x8000603D, 0x80002025)

        # Simulate the eFuse completion flag and DLL status at register reads.
        cpu.hook_add(
            UC_HOOK_MEM_READ, lambda *_: write(efuse + 8, 1), begin=efuse + 8, end=efuse + 8
        )
        if lock:
            cpu.hook_add(UC_HOOK_MEM_READ, ready, begin=dll, end=dll)
        cpu.hook_add(UC_HOOK_MEM_WRITE, check_order, begin=csr, end=efuse)
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, CODE | 1)
        cpu.reg_write(UC_ARM_REG_R0, HCLK)
        cpu.emu_start(self.addr["sf_clock_set_hclk"], CODE, count=1_000_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), CODE)
        self.assertEqual(read(efuse), 5)
        return cpu.reg_read(UC_ARM_REG_R0), read(csr), read(dll) & 1

    def test_switch_after_power_and_dll_setup(self):
        self.assertEqual(self.run_clock(), (SF_OK, 0x1003, 1))

    def test_missing_factory_trim_keeps_hxt48(self):
        self.assertEqual(self.run_clock(s1=0), (SF_ERR_IO, 0x1001, 0))

    def test_missing_dll_lock_keeps_hxt48(self):
        self.assertEqual(self.run_clock(lock=False), (SF_ERR_TIMEOUT, 0x1001, 0))

    def run_port(self, step):
        cpu = self.cpu
        output = []
        ticks = 0x90000000  # The first 10-second interval crosses zero.

        def counter(cpu, access, addr, size, value, arg):
            nonlocal ticks
            ticks = (ticks + step) & 0xFFFFFFFF
            cpu.mem_write(addr, struct.pack("<I", ticks))

        def log(cpu, pc, size, arg):
            raw = cpu.mem_read(cpu.reg_read(UC_ARM_REG_R0), 256)
            output.append(raw.split(b"\0", 1)[0].decode("ascii"))
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        cpu.mem_map(0x50000000, 0x1000)  # RCC with HCLK at 48 MHz, as handed off.
        cpu.mem_write(0x50000020, struct.pack("<II", 0x1001, 0x24101))
        pc = self.addr["sf_log_write"] & ~1
        cpu.hook_add(UC_HOOK_CODE, log, begin=pc, end=pc)
        cpu.hook_add(UC_HOOK_MEM_READ, counter, begin=CYCCNT, end=CYCCNT)
        cpu.reg_write(UC_ARM_REG_R0, 1)  # One real iteration per seed.
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, CODE | 1)
        cpu.emu_start(self.addr["sf_coremark_run"], CODE, count=3_000_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), CODE)
        self.assertEqual(cpu.mem_read(DEMCR, 4), bytes(4))
        self.assertEqual(cpu.mem_read(DWT, 4), bytes(4))
        return cpu.reg_read(UC_ARM_REG_R0), "".join(output)

    def test_both_seeds(self):
        ok, output = self.run_port(10 * 48_000_000)
        self.assertEqual(ok, 1, output)
        self.assertEqual(output.count("Correct operation validated."), 2)
        self.assertEqual(output.count("CoreMark/MHz"), 1)
        self.assertIn("Compiler version : " + os.environ["EXPECTED_COMPILER"], output)
        cfg = self.image["instances"]["coremark"]["benchmark"]["config"]
        self.assertIn("Compiler flags   : -" + cfg["optimization"], output)
        self.assertIn("-mfpu=fpv5-sp-d16 -mfloat-abi=hard", output)
        for seed, crc in [("e9f5", "e714"), ("18f2", "e3c1")]:
            self.assertIn("seedcrc          : 0x" + seed, output)
            self.assertIn("[0]crclist       : 0x" + crc, output)

    def test_short_run_is_rejected(self):
        ok, output = self.run_port(48_000_000)
        self.assertEqual(ok, 0)
        self.assertEqual(output.count("ERROR! Must execute"), 2)
        self.assertNotIn("CoreMark/MHz", output)

    def test_counter_must_advance(self):
        ok, output = self.run_port(0)
        self.assertEqual(ok, 0)
        self.assertIn("requires the DWT cycle counter", output)


class NorClockTest(unittest.TestCase):
    """Execute the SRAM loader's clock change against simulated RCC and MPI registers."""

    def start(self, product="sf32lb57_lcd_coremark", *, locked=True, busy=False):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/examples/{product}/firmware_bootloader.elf"
        mpi, source, divider = (
            (0x50043000, 8, 4) if product == "mosaico_lvgl" else (0x50042000, 6, 3)
        )
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(0x20020000, 0x30000)
        cpu.mem_map(0x50000000, 0x100000)
        with Path(files.Rlocation(key)).open("rb") as f:
            elf = ELFFile(f)
            section = elf.get_section_by_name(".text")
            cpu.mem_write(section["sh_addr"], section.data())
            table = elf.get_section_by_name(".symtab")
            entry = table.get_symbol_by_name("sf_clock_nor_start")[0]["st_value"]
        csr, dll, div = 0x50000020, 0x50000030, mpi + 0xC

        def read(addr):
            return int.from_bytes(cpu.mem_read(addr, 4), "little")

        def write(addr, value):
            cpu.mem_write(addr, struct.pack("<I", value))

        write(0x500C0008, 0xC0000007)  # HXT48 ready
        write(csr, 0x1001)
        write(dll, 0x0203FA40)
        write(div, 1)
        write(mpi + 0x10, int(busy) << 31)

        def ready(cpu, access, addr, size, value, arg):
            if locked and read(dll) & 1:
                write(dll, read(dll) | (1 << 31))

        def select(cpu, access, addr, size, value, arg):
            self.assertEqual(value >> source & 3, 2)
            self.assertEqual(read(div) & 0xFF, divider)
            self.assertEqual(read(dll) & 0x8000603D, 0x8000202D)
            self.assertFalse(busy)

        cpu.hook_add(UC_HOOK_MEM_READ, ready, begin=dll, end=dll)
        cpu.hook_add(UC_HOOK_MEM_WRITE, select, begin=csr, end=csr)
        cpu.reg_write(UC_ARM_REG_SP, 0x20050000)
        cpu.reg_write(UC_ARM_REG_LR, DATA | 1)
        cpu.emu_start(entry, DATA, count=1_000_000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), DATA)
        return cpu.reg_read(UC_ARM_REG_R0), read(csr), read(div)

    def test_flash_divider_precedes_dll2_selection(self):
        self.assertEqual(self.start(), (1, 0x1081, 3))
        self.assertEqual(self.start("mosaico_lvgl"), (1, 0x1201, 4))

    def test_dll_timeout_or_busy_bus_preserves_rom_source(self):
        self.assertEqual(self.start(locked=False), (0, 0x1001, 1))
        self.assertEqual(self.start(busy=True), (0, 0x1001, 1))


if __name__ == "__main__":
    unittest.main()
