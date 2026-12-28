"""Boot policies bind an application to one selected layout, without editing its manifest."""

import json
import tempfile
import unittest
from copy import deepcopy
from pathlib import Path

from components.ftab.generate import encode_ftab
from tools.config import ROOT, ConfigError, Resolver, read_yaml


class BootModeTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.path = self.root / "product.yaml"
        self.app = read_yaml(ROOT / "examples/sf32lb57_lcd_lvgl/product.yaml")
        self.path.write_text(json.dumps(self.app))
        self.resolver = Resolver()

    def test_same_application_and_resolver_in_both_modes(self):
        original = deepcopy(self.app)
        default = self.resolver.resolve(self.path, self.app)
        sram = self.resolver.resolve(self.path, self.app, mode="sram")
        self.assertEqual(default.plan, self.resolver.resolve(self.path, self.app, mode="xip").plan)
        self.assertEqual(default.plan, self.resolver.resolve(self.path, self.app).plan)
        self.assertEqual(self.app, original)
        self.assertEqual(default.menu, sram.menu)
        self.assertNotIn("bootloader.runtime", default.menu)
        self.assertEqual(default.plan["mode"], "xip")
        self.assertEqual(sram.plan["mode"], "sram")
        app = default.plan["images"]["app"]
        other = sram.plan["images"]["app"]
        self.assertEqual(app["components"], other["components"])
        self.assertEqual(app["code"]["origin"], 0x12020000)
        self.assertEqual(other["code"]["origin"], 0x20010000)
        self.assertEqual(other["ram"]["origin"], 0x20050000)
        self.assertEqual(sram.plan["bundle_size"], 0x40000)
        self.assertEqual(set(sram.plan["images"]), {"app"})
        self.assertNotIn("ptab", sram.plan)
        self.assertNotIn("bundle_size", default.plan)
        bl = default.plan["images"]["bootloader"]
        self.assertEqual((bl["runtime"], bl["xip"], bl["lifetime"]), ("baremetal", False, "boot"))
        self.assertEqual(set(bl["components"]), {"startup", "bootloader"})

    def test_only_selected_layout_is_an_input(self):
        ram = self.root / "sram.yaml"
        nor = self.root / "ptab.overlay.yaml"
        nor.write_text("malformed: [")
        sram = self.resolver.resolve(self.path, mode="sram")
        self.assertNotIn(nor, sram.inputs)
        self.assertIn(ram, sram.inputs)
        with self.assertRaises(ConfigError):
            self.resolver.resolve(self.path)
        nor.unlink()
        ram.write_text("malformed: [")
        xip = self.resolver.resolve(self.path)
        self.assertNotIn(ram, xip.inputs)
        self.assertIn(nor, xip.inputs)
        with self.assertRaises(ConfigError):
            self.resolver.resolve(self.path, mode="sram")

    def test_sram_override_is_local_and_requires_exact_image_names(self):
        layout = {
            "format": 1,
            "bundle_size": 0x40000,
            "images": {
                "app": {
                    "slot": {"offset": 0, "size": 0x40000},
                    "code": {"region": "hp_sram", "offset": 0x10000, "size": 0x40000},
                    "ram": {"region": "hp_sram", "offset": 0x50000, "size": 0x20000},
                }
            },
        }
        ram = self.root / "sram.yaml"
        ram.write_text(json.dumps(layout))
        image = self.resolver.resolve(self.path, mode="sram").plan["images"]["app"]
        self.assertEqual(image["ram"]["size"], 0x20000)
        layout["images"]["extra"] = layout["images"]["app"]
        ram.write_text(json.dumps(layout))
        with self.assertRaisesRegex(ConfigError, "exactly"):
            self.resolver.resolve(self.path, mode="sram")
        ram.unlink()
        ram.symlink_to(self.path)
        with self.assertRaisesRegex(ConfigError, "project-local"):
            self.resolver.resolve(self.path, mode="sram")

    def test_update_slots_are_paired_and_absent_from_the_rom_table(self):
        path = self.root / "ptab.overlay.yaml"
        single = self.resolver.resolve(self.path).plan["ptab"]
        overlay = read_yaml(ROOT / "examples/sf32lb57_lcd_storage/ptab.overlay.yaml")
        path.write_text(json.dumps(overlay))
        table = self.resolver.resolve(self.path).plan["ptab"]
        self.assertEqual(table["ota"], {"app": "main_b", "data": "otadata"})
        self.assertEqual(table["bindings"]["otadata"], "otadata")
        self.assertEqual(encode_ftab(table), encode_ftab(single))
        for index, change in ((0, {"size": "6MB"}), (1, {"size": "4KB"}), (1, {"subtype": "raw"})):
            layout = deepcopy(overlay)
            layout["partitions"][index].update(change)
            path.write_text(json.dumps(layout))
            with self.subTest(change=change), self.assertRaisesRegex(ConfigError, "ptab"):
                self.resolver.resolve(self.path)

    def test_invalid_mode_and_bootloader_injection(self):
        with self.assertRaisesRegex(ConfigError, "unknown boot mode"):
            self.resolver.resolve(self.path, mode="test")
        self.app["images"]["bootloader"] = self.app["images"]["app"]
        with self.assertRaisesRegex(ConfigError, "reserved image"):
            self.resolver.resolve(self.path, self.app)
        presets = self.root / "configs"
        presets.mkdir()
        (presets / "bad.yaml").write_text("format: 1\nimages:\n  bootloader: {runtime: rtx5}\n")
        with self.assertRaisesRegex(ConfigError, "unknown image"):
            self.resolver.resolve(self.path, preset="bad")

    def test_sram_layout_cannot_place_code_or_data_in_nor(self):
        window = {"region": "hp_sram", "offset": 0x10000, "size": 0x10000}
        for field in ("code", "ram"):
            image = {"slot": {"offset": 0, "size": 0x10000}, "code": window, "ram": window}
            image[field] = {**window, "region": "mpi2_nor"}
            layout = {"format": 1, "bundle_size": 0x10000, "images": {"app": image}}
            (self.root / "sram.yaml").write_text(json.dumps(layout))
            with self.subTest(field=field), self.assertRaisesRegex(ConfigError, "NOR"):
                self.resolver.resolve(self.path, mode="sram")

    def test_unavailable_modes_fail_before_linking(self):
        for example, mode, error in [
            ("nano", "xip", "bootable NOR"),
            ("minimal", "xip", "bootable NOR"),
            ("freertos", "xip", "bootable NOR"),
            ("dual", "xip", "one HCPU"),
            ("sf32lb57_lcd_ble", "sram", "ROM extensions"),
            ("sf32lb57_lcd_gatt", "sram", "ROM extensions"),
        ]:
            with self.subTest(example=example), self.assertRaisesRegex(ConfigError, error):
                self.resolver.resolve(ROOT / "examples" / example / "product.yaml", mode=mode)
