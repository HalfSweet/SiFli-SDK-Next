"""Reject stale CoreMark firmware, counter wrap and invalid XIP handoff."""

import unittest
from unittest.mock import Mock, patch

from tools.config import ROOT, ConfigError, Resolver
from tools.coremark57 import DLL2CR, MPI2_PSCLR, check_result, verify_xip
from tools.serial57 import CCR, CFGR, CFSR, CPACR, CSR, DLL1CR, HFSR, HXT_CR1, VTOR


class CoreMarkRunnerTest(unittest.TestCase):
    def setUp(self):
        product = ROOT / "examples/sf32lb57_lcd_coremark/product.yaml"
        self.image = Resolver().resolve(product).plan["images"]["app"]
        config = self.image["instances"]["coremark"]["benchmark"]["config"]
        self.lines = ["HCPU clock (Hz)  : 240000000"]
        for seed in ("0xe9f5", "0x18f2"):
            self.lines.extend(
                [
                    "Total ticks      : 2880000000",
                    f"Iterations       : {config['iterations']}",
                    "Compiler version : GCC 14.2.1 20241119",
                    f"Compiler flags   : -{config['optimization']} -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard",
                    f"seedcrc          : {seed}",
                    "Correct operation validated.",
                ]
            )
        self.lines.append("SF32LB57-LCD PASS")

    def test_validate_both_intervals_and_cross_check_wall_time(self):
        check_result(self.image, self.lines, 24.17, "gcc")
        with self.assertRaisesRegex(ConfigError, "counter wrap"):
            check_result(self.image, self.lines, 42.06, "gcc")
        with self.assertRaisesRegex(ConfigError, "compiler"):
            check_result(self.image, self.lines, 24.17, "atfe")
        for value, replacement in (
            ("GCC 14.2.1 20241119", "GCC 13.2.1 20231009"),
            ("240000000", "48000000"),
            ("2880000000", "2200000000"),
            ("-mfloat-abi=hard", "-mfloat-abi=soft"),
            ("0x18f2", "0xe9f5"),
            ("Correct operation validated.", "ERROR"),
            ("SF32LB57-LCD PASS", "SF32LB57-LCD FAIL"),
        ):
            lines = [s.replace(value, replacement) for s in self.lines]
            with self.subTest(value=value), self.assertRaises(ConfigError):
                check_result(self.image, lines, 24.17, "gcc")

    def test_sram_only_policy_does_not_map_nor(self):
        product = ROOT / "examples/sf32lb57_lcd_coremark/product.yaml"
        image = Resolver().resolve(product, mode="sram").plan["images"]["app"]
        regions = image["instances"]["mpu"]["policy"]["regions"]
        self.assertEqual({r["attr"] for r in regions}, {"sram"})

    @patch("builtins.print")
    def test_verify_live_nor_clock(self, _print):
        base = self.image["code"]["origin"]
        words = {
            VTOR: base,
            CFSR: 0,
            HFSR: 0,
            CPACR: 0xF0003C,
            CCR: 0x30201,
            0xE000ED94: 5,
            CSR: 0x1083,
            CFGR: 0x26101,
            DLL1CR: 0x8203BA65,
            HXT_CR1: 0x1CA94A6F,
            DLL2CR: 0x8203BA6D,
            MPI2_PSCLR: 3,
        }
        link = Mock()
        link.read.side_effect = words.__getitem__
        verify_xip(link, self.image)
        for reg, bit in [
            (VTOR, 16),
            (HFSR, 30),
            (CFSR, 0),
            (CSR, 7),
            (DLL2CR, 31),
            (DLL2CR, 2),
            (MPI2_PSCLR, 1),
            (CCR, 17),
            (CCR, 16),
            (0xE000ED94, 0),
        ]:
            with (
                self.subTest(reg=reg),
                patch.dict(words, {reg: words[reg] ^ (1 << bit)}),
                self.assertRaises(ConfigError),
            ):
                verify_xip(link, self.image)
        self.image["instances"]["mpu"]["policy"]["config"]["data_cache"] = False
        with self.assertRaisesRegex(ConfigError, "cache policy"):
            verify_xip(link, self.image)
        words[CCR] &= ~(1 << 16)
        verify_xip(link, self.image)
