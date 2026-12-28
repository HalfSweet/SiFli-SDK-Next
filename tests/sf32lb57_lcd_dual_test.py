"""Verify both SF32LB57 RAM images and execute the LCPU reset path."""

import ctypes
import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_PROT_ALL, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

from tools.pack import unpack

FILES = runfiles.Create()
CBUS, SBUS, SIZE = 0x00400000, 0x20400000, 0x6000
MAILBOX = 0x20405C00


def artifact(name, group="examples"):
    return Path(FILES.Rlocation(f"{os.environ['TEST_WORKSPACE']}/{group}/{name}"))


class DualTest(unittest.TestCase):
    def test_core_images(self):
        manifest = json.loads(artifact("dual/firmware.manifest.json").read_bytes())
        plan, payloads = unpack(
            artifact("dual/firmware.plan.json").read_bytes(),
            manifest,
            artifact("dual/firmware.bin").read_bytes(),
        )
        self.assertEqual((plan["board"], plan["soc"]), ("sf32lb57-lcd", "sf32lb57x"))
        self.assertEqual(set(payloads), {"hcpu", "lcpu"})
        for core, runtime, stack, base in (
            ("hcpu", "freertos", 0x2007F700, 0x20010000),
            ("lcpu", "baremetal", MAILBOX - 256, CBUS),
        ):
            with self.subTest(core=core):
                image = plan["images"][core]
                self.assertEqual((image["core"], image["runtime"]), (core, runtime))
                self.assertEqual(
                    (image["processor"], image["code"]["origin"]), ("cortex_m33", base)
                )
                self.assertEqual(struct.unpack_from("<II", payloads[core]), (stack, base + 0x401))
                self.assertEqual(payloads[core], artifact(f"dual/{core}.bin").read_bytes())
                with artifact(f"dual/firmware_{core}.elf").open("rb") as stream:
                    elf = ELFFile(stream)
                    self.assertEqual(elf["e_machine"], "EM_ARM")
                    symbols = {s.name for s in elf.get_section_by_name(".symtab").iter_symbols()}
                self.assertIn("sf_entry", symbols)
                self.assertEqual("lcpu_result" in symbols, core == "lcpu")
                for name in ("vTaskStartScheduler", "sf_i2c_hw_transfer", "sf_aw9523_probe"):
                    self.assertEqual(name in symbols, core == "hcpu")
        # The standalone HCPU test exercises this same image with modeled I2C and USART.
        self.assertEqual(payloads["hcpu"], artifact("sf32lb57_lcd/app.bin", "tests/sram").read_bytes())

    def test_lcpu_reset_from_shared_sram(self):
        raw = artifact("dual/lcpu.bin").read_bytes()
        with artifact("dual/firmware_lcpu.elf").open("rb") as stream:
            symbols = {
                s.name: s["st_value"]
                for s in ELFFile(stream).get_section_by_name(".symtab").iter_symbols()
            }

        # Give both buses the same backing bytes. Poison RAM to catch missing C initialization.
        bank = ctypes.create_string_buffer(b"\xa5" * SIZE, SIZE)
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        for base in (CBUS, SBUS):
            cpu.mem_map_ptr(base, SIZE, UC_PROT_ALL, ctypes.addressof(bank))
        cpu.mem_map(0xE000E000, 0x1000)
        cpu.mem_write(SBUS, raw)
        self.assertEqual(cpu.mem_read(CBUS, len(raw)), raw)
        stack, pc = struct.unpack_from("<II", raw)
        cpu.reg_write(UC_ARM_REG_SP, stack)
        cpu.emu_start(pc, 0, timeout=1_000_000, count=5000)

        def word(address):
            return int.from_bytes(cpu.mem_read(address, 4), "little")

        self.assertEqual(word(0xE000ED08), CBUS)
        self.assertEqual(word(symbols["lcpu_vector"]), CBUS)
        self.assertEqual(word(symbols["lcpu_result"]), 0x4C435055)
        self.assertEqual(cpu.mem_read(MAILBOX, 0x400), b"\xa5" * 0x400)
        self.assertEqual(cpu.mem_read(CBUS, len(raw)), raw)


if __name__ == "__main__":
    unittest.main()
