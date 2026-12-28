"""Configuration, flash packaging and serial checks for the SF32LB57-LCD ROM service."""

import unittest
from typing import ClassVar

from components.nor.manifest import describe
from tools.ble57 import check_boot, check_gatt_boot
from tools.config import ROOT, ConfigError, Resolver, read_yaml
from tools.resources import Resources

PRODUCT = ROOT / "examples/sf32lb57_lcd_ble/product.yaml"
GATT = ROOT / "examples/sf32lb57_lcd_gatt/product.yaml"


class BluetoothProductTest(unittest.TestCase):
    def test_rom_profile_and_menu(self):
        result = Resolver().resolve(PRODUCT)
        plan = result.plan
        image = plan["images"]["lcpu"]
        self.assertEqual((image["core"], image["runtime"]), ("lcpu", "baremetal"))
        self.assertEqual((image["load"], image["clock_hz"]), (0x20410000, 24_000_000))
        self.assertEqual((image["code"]["origin"], image["code"]["size"]), (0x20410000, 0x3600))
        self.assertNotIn("slot", image)
        self.assertNotIn("ram", image)
        for key in ("dma:dma2.ch8", "peripheral:BT_PHY", "peripheral:MAILBOX1.CH0"):
            self.assertEqual(plan["owners"][key], "lcpu.bluetooth")
        host = plan["images"]["app"]["instances"]["bluetooth"]["beacon"]
        self.assertEqual(host["derived"]["interval_units"], 320)
        self.assertEqual(result.menu["app.bluetooth.beacon.scan_ms"]["value"], 750)
        self.assertEqual(result.menu["app.bluetooth.beacon.local_name"]["source"], "application")

    def test_gpadc_needs_an_explicit_owner(self):
        plan = Resolver().resolve(PRODUCT).plan
        self.assertEqual(plan["owners"]["peripheral:GPADC"], "lcpu.bluetooth (startup)")
        self.assertEqual(set(plan["images"]["app"]["forbidden_symbols"]), {"sf_gpadc1"})
        product = read_yaml(PRODUCT)
        product["images"]["app"]["peripherals"] = ["gpadc1", "uart1"]
        plan = Resolver().resolve(PRODUCT, product).plan
        self.assertEqual(plan["owners"]["peripheral:GPADC"], "app.peripherals (gpadc1)")
        forbidden = plan["images"]["app"]["forbidden_symbols"]
        self.assertIn("sf_i2c_hw1", forbidden)
        self.assertFalse({"sf_gpadc1", "sf_uart_hw1"} & forbidden.keys())

    def test_gatt_profile(self):
        result = Resolver().resolve(GATT)
        app = result.plan["images"]["app"]
        self.assertEqual(app["runtime"], "freertos")
        host = app["instances"]["ble_host"]["peripheral"]
        self.assertEqual(host["derived"]["interval_units"], 160)
        self.assertEqual(
            result.menu["app.ble_host.peripheral.local_name"]["value"], "SiFli-57-GATT"
        )
        self.assertEqual(
            result.plan["images"]["lcpu"], Resolver().resolve(PRODUCT).plan["images"]["lcpu"]
        )

    def test_gatt_bonds_select_the_secure_host(self):
        app = Resolver().resolve(GATT, preset="bonds").plan["images"]["app"]
        self.assertEqual(app["features"], ["ble_host.bonds_4", "ble_host.secure"])
        self.assertEqual(Resolver().resolve(GATT).plan["images"]["app"]["features"], [])
        product = read_yaml(GATT)
        product["images"]["app"]["components"]["ble_host"]["peripheral"]["bonds"] = 3
        with self.assertRaises(ConfigError):
            Resolver().resolve(GATT, product)

    def test_gatt_needs_freertos_and_a_controller(self):
        for runtime in ("baremetal", "rtx5", "freertos"):
            product = read_yaml(GATT)
            images = product["images"]
            images["app"]["runtime"] = runtime
            if runtime == "freertos":
                del images["lcpu"]
            with self.subTest(runtime=runtime), self.assertRaisesRegex(ConfigError, "BLE Host"):
                Resolver().resolve(GATT, product)

    def test_gatt_advertising_limits(self):
        for bad in [{"local_name": "a" * 27}, {"interval_ms": 19}, {"interval_ms": 26}]:
            product = read_yaml(GATT)
            product["images"]["app"]["components"]["ble_host"]["peripheral"].update(bad)
            with self.subTest(bad=bad), self.assertRaises(ConfigError):
                Resolver().resolve(GATT, product)

    def test_invalid_host_configuration(self):
        for bad in [
            {"local_name": "A" * 27},
            {"local_name": "A\nB"},
            {"interval_ms": 101},
            {"interval_ms": 0},
            {"scan_ms": 5001},
        ]:
            product = read_yaml(PRODUCT)
            product["images"]["app"]["components"]["bluetooth"]["beacon"].update(bad)
            with self.subTest(bad=bad), self.assertRaises(ConfigError):
                Resolver().resolve(PRODUCT, product)

    def test_require_matching_rom_service_and_parent(self):
        for override in [
            {"core": "hcpu"},
            {"rom": "unknown"},
            {"embedded_in": "lcpu"},
            {"embedded_in": "bootloader"},
            {"runtime": "freertos"},
            {"partition": "main", "data": "hcpu_ram_data"},
            None,
        ]:
            product = read_yaml(PRODUCT)
            if override:
                product["images"]["lcpu"].update(override)
            else:
                del product["images"]["lcpu"]
            with self.subTest(override=override), self.assertRaises(ConfigError):
                Resolver().resolve(PRODUCT, product)

    def test_collision_with_rom_or_calibration(self):
        images = read_yaml(PRODUCT)["images"]
        board = Resolver().board("sf32lb57-lcd")
        resources = Resources(board, None)
        resources.rom_extension("lcpu", images["lcpu"], images)
        for region, offset in (("lp_sram", 0), ("lp_extra", 0xA000), ("lp_extra", 0xDA00)):
            with self.subTest(offset=offset), self.assertRaisesRegex(ConfigError, "probe.*lcpu"):
                resources.reserve({"region": region, "offset": offset, "size": 4}, "probe")
        board["fixed"] = {"capture": {"dma": ["dma2.ch8"]}}
        with self.assertRaisesRegex(ConfigError, "dma2.ch8.*lcpu.bluetooth.*board.fixed.capture"):
            Resources(board, None).rom_extension("lcpu", images["lcpu"], images)

    def test_manifest_requires_exactly_one_copy(self):
        plan = Resolver().resolve(PRODUCT).plan
        files = {
            "app": b"app:extension",
            "lcpu": b"extension",
            "bootloader": b"BL2",
            "ftab": b"table",
        }
        layout = describe(plan, files)
        self.assertNotIn("lcpu.bin", layout["files"])
        self.assertEqual(layout["embedded"]["lcpu.bin"]["offset"], 4)
        for app in (b"app", files["app"] * 2):
            with self.assertRaisesRegex(ValueError, "single matching payload"):
                describe(plan, {**files, "app": app})


class InstalledFirmwareTest(unittest.TestCase):
    lines: ClassVar[list[str]] = [
        "HCPU CPUID=410fd214",
        "LCPU CPUID=410fd215",
        "LCPU VTOR=00000000",
        "IPC challenge=03d95ea6",
        "IPC response=a0ec0354",
        "LCPU ROM PATCH + RF + IPC OK",
        "HCI version=00000011",
        "HCI manufacturer=00000a4c",
        "LE scan reports=0000002e",
        "LE ADV ON example",
        "IPC HCI commands=0000000d",
        "SF32LB57-LCD CYCLE OK",
        "IPC HCI commands=0000000e",
        "SF32LB57-LCD CYCLE OK",
    ]
    msg: ClassVar[list[int]] = [0x53464231, 0x03D95EA6, 0xA0EC0354, 0x410FD215, 0, 0x4C504F4B]

    def test_gatt_startup_requires_both_cores_and_advertising(self):
        boot = self.lines[:6]
        ready = "FREERTOS BLE HOST READY"
        adv = "GATT ADV ON example"
        check_gatt_boot(boot + [ready, adv], "example", self.msg)
        for extra in (
            [adv],
            [ready],
            [adv, ready],
            [ready, ready, adv],
            [ready, "GATT ADV ON old"],
        ):
            with self.subTest(extra=extra), self.assertRaises(ConfigError):
                check_gatt_boot(boot + extra, "example", self.msg)
        with self.assertRaisesRegex(ConfigError, "live mailbox"):
            check_gatt_boot(boot + [ready, adv], "example", self.msg[:-1])

    def test_busy_and_quiet_environment(self):
        self.assertEqual(check_boot(self.lines, "example", self.msg, 750), 46)
        quiet = self.lines.copy()
        quiet[8] = "LE scan reports=00000000"
        self.assertEqual(check_boot(quiet, "example", self.msg, 750), 0)
        quiet[10] = "IPC HCI commands=00000008"
        quiet[12] = "IPC HCI commands=00000009"
        self.assertEqual(check_boot(quiet, "example", self.msg, 0), 0)

    def test_reject_stale_partial_and_repeated_replies(self):
        for field in range(len(self.msg)):
            msg = self.msg.copy()
            msg[field] ^= 1
            with self.subTest(field=field), self.assertRaisesRegex(ConfigError, "live mailbox"):
                check_boot(self.lines, "example", msg, 750)
        for index, bad in [
            (1, self.lines[0]),
            (4, "IPC response=00000001"),
            (8, "LE scan reports=-1"),
            (9, "LE ADV ON factory"),
            (12, self.lines[10]),
            (13, ""),
        ]:
            lines = self.lines.copy()
            lines[index] = bad
            with self.subTest(index=index), self.assertRaises(ConfigError):
                check_boot(lines, "example", self.msg, 750)
