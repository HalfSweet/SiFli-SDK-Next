"""Boot both images in a single bundle and check their independent LVGL settings."""

import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33


class ImageConfigTest(unittest.TestCase):
    def test_shared_application(self):
        files = runfiles.Create()
        base = f"{os.environ['TEST_WORKSPACE']}/tests/fixtures/lvgl/firmware"
        images = json.loads(Path(files.Rlocation(base + ".plan.json")).read_text())["images"]
        bundle = Path(files.Rlocation(base + ".bin")).read_bytes()
        for name, kib in (("ui", 64), ("compact", 48)):
            with self.subTest(image=name):
                with Path(files.Rlocation(f"{base}_{name}.elf")).open("rb") as stream:
                    table = ELFFile(stream).get_section_by_name(".symtab")
                    status = table.get_symbol_by_name("sf_exit_status")[0]["st_value"]
                image = images[name]
                cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
                cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
                for region in ("code", "ram"):
                    cpu.mem_map(image[region]["origin"], image[region]["size"])
                cpu.mem_map(0xE000E000, 4096)
                slot = image["slot"]
                data = bundle[slot["offset"] : slot["offset"] + slot["size"]]
                cpu.mem_write(image["code"]["origin"], data)
                sp, pc = struct.unpack_from("<II", data)
                cpu.reg_write(UC_ARM_REG_SP, sp)
                cpu.emu_start(pc, 0, timeout=2_000_000, count=2_000_000)
                self.assertEqual(struct.unpack("<i", cpu.mem_read(status, 4))[0], kib * 1024)


if __name__ == "__main__":
    unittest.main()
