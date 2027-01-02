"""The images that a host loads through the debug interface."""

import json
import os
import struct
import unittest
from pathlib import Path

from python.runfiles import runfiles
from elftools.elf.elffile import ELFFile

from components.secboot.format import (
    DEFAULT_BLOCK_SIZE,
    DEFAULT_FLAGS,
    load_root_key,
    pad_image,
    verify_dfu_cmac,
)

FILES = runfiles.Create()
LOAD = 0x20010000


class FlashStubTest(unittest.TestCase):
    def test_image_runs_from_the_load_address(self):
        for series in ("sf32lb52", "sf32lb57", "sf32lb57_usb"):
            with self.subTest(series=series):
                folder = f"{os.environ['TEST_WORKSPACE']}/components/flash_stub/{series}"
                image = Path(FILES.Rlocation(f"{folder}/app.bin")).read_bytes()
                plan = json.loads(Path(FILES.Rlocation(f"{folder}/firmware.plan.json")).read_text())
                self.assertEqual(plan["mode"], "sram")
                self.assertLessEqual(len(image), 0x8000)
                stack, entry = struct.unpack_from("<II", image)
                self.assertTrue(entry & 1)
                self.assertTrue(LOAD <= entry < LOAD + len(image))
                self.assertGreater(stack, LOAD + 0x8000)

    def test_sf32lb57_signed_dfu_image(self):
        for series in ("sf32lb57", "sf32lb57_usb"):
            with self.subTest(series=series):
                folder = f"{os.environ['TEST_WORKSPACE']}/components/flash_stub/{series}"
                raw = Path(FILES.Rlocation(f"{folder}/app.bin")).read_bytes()
                signed = Path(FILES.Rlocation(f"{folder}/app_sign.bin")).read_bytes()
                info, payload = verify_dfu_cmac(signed, load_root_key())
                self.assertEqual(info.block_size, DEFAULT_BLOCK_SIZE)
                self.assertEqual(info.flags, DEFAULT_FLAGS)
                self.assertEqual(payload, pad_image(raw))

    def test_sf32lb57_usb_links_cherryusb_and_usbc_irq(self):
        folder = f"{os.environ['TEST_WORKSPACE']}/components/flash_stub/sf32lb57_usb"
        elf_path = Path(FILES.Rlocation(f"{folder}/firmware_app.elf"))
        with elf_path.open("rb") as stream:
            symtab = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {sym.name: sym["st_value"] for sym in symtab.iter_symbols()}
        self.assertIn("usbd_initialize", symbols)
        self.assertIn("usbd_cdc_acm_init_intf", symbols)
        self.assertIn("USBD_IRQHandler", symbols)
        self.assertIn("USBC_IRQHandler", symbols)
        self.assertNotEqual(symbols["USBC_IRQHandler"], symbols["Default_Handler"])
        # Verify the per-image usb_config.h took effect (default g_usbd_core is 1280 bytes).
        with elf_path.open("rb") as stream:
            symtab = ELFFile(stream).get_section_by_name(".symtab")
            g_core = symtab.get_symbol_by_name("g_usbd_core")
            self.assertIsNotNone(g_core)
            self.assertLess(g_core[0]["st_size"], 1024)


if __name__ == "__main__":
    unittest.main()
