"""Check generated routes, package filters and the C constant-folding boundary."""

import ast
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from components.pinmux.generate import ROOT as PINMUX
from components.pinmux.generate import generate
from components.silicon_schema.model import SiliconSchema

ROOT = PINMUX.parents[1]
PARTS = ast.literal_eval((PINMUX / "parts.bzl").read_text().split("=", 1)[1])


class PinmuxTest(unittest.TestCase):
    def compile(self, target, source, *, opt="-Os", link=True, reject=False):
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / "test"
            args = [
                os.environ.get("CC", "cc"),
                "-Wall",
                "-Wextra",
                "-Werror",
                "-std=c11",
                opt,
                "-I",
                str(ROOT),
                f"-DSF_PINMUX_TARGET={target}",
                "-o",
                str(output),
            ]
            if not link:
                args.append("-c")
            process = subprocess.run(
                [*args, "-x", "c", "-"], input=source, capture_output=True, text=True, check=False
            )
            if reject:
                self.assertNotEqual(process.returncode, 0)
                self.assertIn("pinmux: signal is unavailable", process.stderr)
                return
            self.assertEqual(process.returncode, 0, process.stderr)
            if link:
                return subprocess.check_output([output], text=True)

    def test_checked_in_routes(self):
        for path, content in generate((52, 57)):
            if path.endswith(".bzl"):
                expected = ast.literal_eval(content.split("=", 1)[1])
                self.assertEqual(expected, {p: n for p, n in PARTS.items() if n // 100 in (52, 57)})
            else:
                # Verify tokens independently of the maintainer's clang-format version.
                self.assertEqual((PINMUX / path).read_text().split(), content.split())

    def test_new_bonded_bank_requires_hardware_support(self):
        db = SiliconSchema("SF32LB57x")
        db.variant("sf32lb57gyd7n6")["pins"].append({"number": "test", "pad": "PB00"})
        with (
            patch("components.pinmux.generate.SiliconSchema", return_value=db),
            self.assertRaisesRegex(ValueError, "PB register adapter"),
        ):
            list(generate((57,)))

    def test_constant_calls_link_without_the_group_resolver(self):
        for part, clk, scl in (
            ("sf32lb52jud6", 2, 0x06004804),
            ("sf32lb57gyd7n6", 1, 16),
        ):
            source = f"""
#include "components/pinmux/pinmux.h"
sf_err_t sf_pin_commit(sf_pad_t pad, uint32_t code, const sf_pin_config_t *cfg)
{{
    if (pad == SF_PA28 && !cfg && code == {clk}) return SF_OK;
    if (pad == SF_PA41 && cfg && code == {scl}) return SF_OK;
    return SF_ERR_INVALID_ARG;
}}
int main(void)
{{
    static const sf_pin_config_t cfg = {{.signal = SF_I2C1_SCL, .pull = SF_PULL_UP}};
    return sf_pin_connect(SF_PA28, SF_SPI1_CLK) || sf_pin_configure(SF_PA41, &cfg);
}}
"""
            self.compile(PARTS[part], source)

    def test_constant_diagnostics(self):
        for part, pad, signal in (
            ("sf32lb52jud6", "PA41", "SPI1_CLK"),
            ("sf32lb520u36", "PA21", "I2C1_SCL"),
            ("sf32lb573ub7n6", "PA51", "GPIO"),
            ("sf32lb57gyd7n6", "SA02", "I2C1_SDA"),
        ):
            with self.subTest(part=part, pad=pad):
                self.compile(
                    PARTS[part],
                    f"""
#include "components/pinmux/pinmux.h"
sf_err_t bad(void) {{return sf_pin_connect(SF_{pad}, SF_{signal});}}
""",
                    link=False,
                    reject=True,
                )

    def test_dynamic_pairs_match_silicon(self):
        # Exercise the public API for every family signal on every pad, including
        # unbonded and incompatible pads. Compare returned FSEL and PINR fields.
        visited = set()
        for model in ("SF32LB52x", "SF32LB52_X", "SF32LB57x"):
            db = SiliconSchema(model)
            for part, variant in db.variants.items():
                target = PARTS[part.lower()]
                if target in visited:
                    continue
                visited.add(target)
                bonded = {pin["pad"] for pin in variant["pins"]}
                with self.subTest(part=part):
                    self.check_pairs(target, db.route_options, bonded)

    def check_pairs(self, target, options, bonded):
        names = sorted(
            {
                "GPIO" if name.startswith("GPIO_") else name
                for funcs in options.values()
                for name in funcs
            }
        )
        pads = sorted(options)
        source = """
#include <stdio.h>
#include "components/pinmux/pinmux.h"
uint32_t sf_pin_group_runtime(sf_pad_t pad, unsigned group) {return sf_pin_group(pad, group);}
sf_err_t sf_pin_commit(sf_pad_t pad, uint32_t code, const sf_pin_config_t *cfg)
{
    (void)pad;
    (void)cfg;
    printf("%u\\n", (unsigned)code);
    return SF_OK;
}
static const sf_pad_t pads[] = {PADS};
static const sf_signal_t signals[] = {SIGNALS};
int main(void)
{
    for (size_t p = 0; p < sizeof(pads) / sizeof(*pads); ++p)
        for (size_t i = 0; i < sizeof(signals) / sizeof(*signals); ++i)
            if (sf_pin_connect(pads[p], signals[i]) != SF_OK) puts("-1");
    return 0;
}
"""
        source = source.replace("PADS", ",".join("SF_" + p for p in pads))
        source = source.replace("SIGNALS", ",".join("SF_" + n for n in names))
        expected = []
        for pad in pads:
            for name in names:
                if name == "GPIO":
                    name = f"GPIO_{pad[1]}{int(pad[2:])}"
                if name not in options[pad] or (pad not in bonded and not pad.startswith("S")):
                    expected.append(-1)
                    continue
                choice = options[pad][name][0]
                value = choice["select"]
                if pinr := choice.get("pinr"):
                    high, low = pinr["bits"]
                    value |= (pinr["offset"] << 8) | (low << 16) | ((high - low + 1) << 24)
                expected.append(value)
        for opt in ("-O0", "-Os"):
            output = self.compile(target, source, opt=opt)
            actual = list(map(int, output.splitlines()))
            self.assertEqual(len(actual), len(expected))
            for idx, result in enumerate(actual):
                if result != expected[idx]:
                    p, n = divmod(idx, len(names))
                    self.fail(f"{opt} {pads[p]} {names[n]} got {result}, expected {expected[idx]}")
