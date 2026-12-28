"""Validate the linked LCPU extension, its embedding, and its return to ROM."""

import io
import json
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

from tools.pack import digest, load_image

FILES = runfiles.Create()
BASE, ENTRY, MSG = 0x20410000, 0x20411001, 0x2A07FC00
VENDOR_SHA256 = "b2856ec25c0c564dbc25b07dd48fe1ea318460741557befacf4e06f8405c4a27"


def artifact(name, product="sf32lb57_lcd_ble"):
    path = f"{os.environ['TEST_WORKSPACE']}/examples/{product}/{name}"
    return Path(FILES.Rlocation(path)).read_bytes()


class ControllerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.images = json.loads(artifact("firmware.plan.json"))["images"]
        cls.manifest = json.loads(artifact("flash.json"))
        cls.image = artifact("lcpu.bin")

    def test_independent_links_and_single_copy_in_nor(self):
        self.assertEqual(set(self.images), {"lcpu", "app", "bootloader"})
        for name, image in self.images.items():
            elf = artifact(f"firmware_{name}.elf")
            binary, details = load_image(name, image, elf)
            self.assertEqual(binary, artifact(f"{name}.bin"))
            table = ELFFile(io.BytesIO(elf)).get_section_by_name(".symtab")
            symbols = {sym.name for sym in table.iter_symbols()}
            self.assertEqual("sf57_patch_entry" in symbols, name == "lcpu")
            for symbol in ("__Vectors", "Reset_Handler", "SystemInit", "__StackLimit"):
                self.assertEqual(symbol in symbols, name != "lcpu")
            self.assertEqual("vTaskStartScheduler" in symbols, name == "app")
            self.assertEqual("sf57_controller_start" in symbols, name == "app")
            files = self.manifest["embedded" if name == "lcpu" else "files"]
            self.assertEqual(details["sha256"], files[f"{name}.bin"]["sha256"])
        self.assertEqual(set(self.manifest["files"]), {"app.bin", "bootloader.bin", "ftab.bin"})
        # The RGB overlay changes only the stack that BL2 must accept.
        self.assertEqual(artifact("ftab.bin"), artifact("ftab.bin", "sf32lb57_lcd_flash"))
        self.assertNotEqual(artifact("bootloader.bin"), artifact("bootloader.bin", "sf32lb57_lcd_flash"))
        for product, stack in (("sf32lb57_lcd_ble", 0x2006FB00), ("sf32lb57_lcd_flash", 0x2002FF00)):
            self.assertEqual(struct.unpack_from("<I", artifact("app.bin", product))[0], stack)
        entry = self.manifest["embedded"]["lcpu.bin"]
        self.assertEqual((entry["container"], entry["load"]), ("app.bin", BASE))
        app, offset = artifact("app.bin"), entry["offset"]
        self.assertEqual(app[offset : offset + entry["length"]], self.image)
        self.assertEqual(app.count(self.image), 1)
        self.assertEqual(struct.unpack_from("<III", self.image), (0x48434150, 11, ENTRY))
        self.assertEqual(digest(self.image[12:0xA84]), VENDOR_SHA256)
        self.assertFalse(any(self.image[0xA84:0x1000]))

    def test_reject_damaged_header_and_vendor_workspace(self):
        raw = artifact("firmware_lcpu.elf")
        base = ELFFile(io.BytesIO(raw)).get_section_by_name(".text")["sh_offset"]
        for offset, value, error in [
            (8, ENTRY - 1, "header"),
            (8, BASE + 0xA85, "header"),
            (0xAC0, 1, "workspace"),
        ]:
            with self.subTest(offset=offset, value=value):
                damaged = bytearray(raw)
                struct.pack_into("<I", damaged, base + offset, value)
                with self.assertRaisesRegex(ValueError, error):
                    load_image("lcpu", self.images["lcpu"], bytes(damaged))

    def test_lcpu_hook_executes_around_vendor_workspace_writes(self):
        for request in (0, 0x53464231):
            cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
            cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
            cpu.mem_map(BASE, 0x4000)
            cpu.mem_write(BASE, self.image)
            cpu.mem_map(0x20400000, 0x2000)
            cpu.mem_map(0x2A07F000, 0x1000)
            cpu.mem_map(0xE000E000, 0x1000)
            cpu.mem_write(0xE000ED00, struct.pack("<I", 0x410FD215))
            challenge = 0xC001CAFE
            cpu.mem_write(MSG, struct.pack("<II", request, challenge))
            cpu.reg_write(UC_ARM_REG_SP, 0x20401C00)
            cpu.reg_write(UC_ARM_REG_LR, BASE + 0x3001)
            # Stub only the vendor call, whose absolute references require the chip ROM.
            calls = []

            def invoke_patch(uc, address, size, data):
                data.append(address)
                uc.mem_write(BASE + 0xA84, b"\xa5" * (0x1000 - 0xA84))

            cpu.mem_write(BASE + 12, b"\x70\x47")  # bx lr
            cpu.hook_add(
                UC_HOOK_CODE, invoke_patch, user_data=calls, begin=BASE + 12, end=BASE + 12
            )
            cpu.emu_start(ENTRY, BASE + 0x3000, timeout=1_000_000, count=1000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), BASE + 0x3000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_SP), 0x20401C00)
            self.assertEqual(calls, [BASE + 12] if request else [])
            response = ((challenge << 7 | challenge >> 25) & 0xFFFFFFFF) ^ 0x4C435055
            expected = (response, 0x410FD215, 0, 0x4C504F4B) if request else (0, 0, 0, 0)
            self.assertEqual(struct.unpack("<4I", cpu.mem_read(MSG + 8, 16)), expected)


if __name__ == "__main__":
    unittest.main()
