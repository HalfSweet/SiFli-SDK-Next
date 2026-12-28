"""The images that a host loads through the debug interface."""

import json
import os
import struct
import unittest
from pathlib import Path

from python.runfiles import runfiles

FILES = runfiles.Create()
LOAD = 0x20010000


class FlashStubTest(unittest.TestCase):
    def test_image_runs_from_the_load_address(self):
        for series in ("sf32lb52", "sf32lb57"):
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


if __name__ == "__main__":
    unittest.main()
