"""Menu edits must stay in the selected project-local configuration layer."""

import io
import json
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

from tools.config import ROOT, ConfigError, Resolver, read_yaml
from tools.menu import menu


class PresetMenuTests(unittest.TestCase):
    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.output = self.enterContext(redirect_stdout(io.StringIO()))
        self.product = root / "product.yaml"
        product = read_yaml(ROOT / "examples/bare/product.yaml")
        product["preset"] = "daily"
        self.product.write_text(json.dumps(product))
        self.original = self.product.read_bytes()
        (root / "configs").mkdir()
        self.default = root / "configs/daily.yaml"
        self.default.write_text("format: 1\ndefaults:\n  pulse: {cycles: 5}  # common timing\n")
        self.other = root / "configs/release.yaml"
        self.other.write_text("format: 1\nimages:\n  app:\n    runtime: rtx5  # scheduler\n")

    def test_default_preset_saves_only_sparse_image_overrides(self):
        changes = ["app.runtime=freertos", "app.pulse.heartbeat.cycles=7"]
        menu(self.product, changes, False, True)
        self.assertEqual(self.product.read_bytes(), self.original)
        self.assertIn("# common timing", self.default.read_text())
        self.assertEqual(
            read_yaml(self.default),
            {
                "format": 1,
                "defaults": {"pulse": {"cycles": 5}},
                "images": {
                    "app": {
                        "runtime": "freertos",
                        "components": {"pulse": {"heartbeat": {"cycles": 7}}},
                    }
                },
            },
        )
        self.assertIn(f"Saved {self.default}", self.output.getvalue())
        resolved = Resolver().resolve(self.product)
        self.assertEqual(resolved.menu["app.pulse.heartbeat.cycles"]["value"], 7)
        self.assertEqual(resolved.menu["app.runtime"]["value"], "freertos")

    def test_explicit_preset_previews_and_saves_without_touching_the_default(self):
        before = self.other.read_bytes()
        default = self.default.read_bytes()
        changes = ["app.pulse.heartbeat.period_ms=77"]
        menu(self.product, changes, False, False, preset="release")
        self.assertIn('app.runtime="rtx5"', self.output.getvalue())
        self.assertIn("app.pulse.heartbeat.period_ms=77", self.output.getvalue())
        self.assertEqual(self.other.read_bytes(), before)
        menu(self.product, changes, False, True, preset="release")
        self.assertIn("# scheduler", self.other.read_text())
        self.assertEqual(self.product.read_bytes(), self.original)
        self.assertEqual(self.default.read_bytes(), default)
        selected = Resolver().resolve(self.product, preset="release")
        self.assertEqual(selected.menu["app.pulse.heartbeat.period_ms"]["value"], 77)

    def test_invalid_edit_cannot_commit_partial_changes(self):
        before = self.default.read_bytes()
        with self.assertRaises(ConfigError):
            menu(
                self.product, ["app.runtime=freertos", "app.pulse.heartbeat.cycles=0"], False, True
            )
        self.assertEqual(self.product.read_bytes(), self.original)
        self.assertEqual(self.default.read_bytes(), before)

    def test_product_without_a_preset_remains_editable(self):
        product = read_yaml(self.product)
        del product["preset"]
        self.product.write_text("# product\n" + json.dumps(product))
        before = self.default.read_bytes()
        menu(self.product, ["app.runtime=freertos"], False, True)
        self.assertIn("# product", self.product.read_text())
        self.assertEqual(read_yaml(self.product)["images"]["app"]["runtime"], "freertos")
        self.assertEqual(self.default.read_bytes(), before)

    def test_interactive_invalid_trial_preserves_last_valid_preview(self):
        key = "app.pulse.heartbeat.cycles"
        with patch("builtins.input", side_effect=[f"{key}=8", f"{key}=0", "save"]):
            menu(self.product, [], True, False)
        self.assertIn("error:", self.output.getvalue())
        self.assertEqual(Resolver().resolve(self.product).menu[key]["value"], 8)
        self.assertEqual(self.product.read_bytes(), self.original)

    def test_concurrent_product_or_preset_change_prevents_save(self):
        for path in [self.product, self.other]:
            with self.subTest(changed=path):
                expected = {p: p.read_bytes() for p in (self.product, self.other)}
                expected[path] += b"\n# external edit\n"

                def finish(_prompt, changed=path, content=expected[path]):
                    changed.write_bytes(content)
                    return "save"

                with (
                    patch("builtins.input", side_effect=finish),
                    self.assertRaisesRegex(ConfigError, "changed while editing"),
                ):
                    menu(self.product, ["app.runtime=freertos"], True, False, preset="release")
                for file, content in expected.items():
                    self.assertEqual(file.read_bytes(), content)
