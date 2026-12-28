"""Project-local preset resolution, validation and firmware identity."""

import json
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.config import ROOT, ConfigError, Resolver, read_yaml
from tools.project import built_product


class ProjectPresetTests(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.path = self.folder / "product.yaml"
        source = ROOT / "examples/freertos"
        shutil.copyfile(source / "product.yaml", self.path)
        self.configs = self.folder / "configs"
        shutil.copytree(source / "configs", self.configs)
        self.resolver = Resolver()

    def resolve(self, **contents):
        (self.configs / "local.yaml").write_text(json.dumps({"format": 1, **contents}))
        return self.resolver.resolve(self.path, preset="local")

    def test_explicit_selection_replaces_the_default_for_one_resolution(self):
        self.assertNotIn("preset", self.resolver.resolve(self.path).plan)
        product = read_yaml(self.path)
        product["preset"] = "debug"
        self.path.write_text(json.dumps(product))
        release = self.resolver.resolve(self.path, preset="release")
        self.assertEqual(release.plan["preset"], "release")
        self.assertIn(self.configs / "release.yaml", release.inputs)
        self.assertNotIn(self.configs / "debug.yaml", release.inputs)
        self.assertEqual(release.plan["images"]["app"]["features"], [])
        self.assertNotIn("app.pulse.activity.rising_only", release.menu)
        self.assertEqual(release.menu["app.pulse.heartbeat.cycles"]["value"], 2)
        debug = self.resolver.resolve(self.path)
        self.assertEqual(debug.plan["preset"], "debug")
        self.assertEqual(debug.plan["images"]["app"]["features"], ["pulse.trace"])
        self.assertEqual(debug.menu["app.pulse.heartbeat.cycles"]["value"], 4)
        self.assertEqual(debug.menu["app.pulse.activity.duty_percent"]["value"], 25)
        self.assertEqual(read_yaml(self.path), product)

    def test_effective_settings_drive_cel_and_ownership(self):
        result = self.resolve(
            defaults={"pulse": {"cycles": 10, "duty_percent": 30}},
            images={"app": {"components": {"pulse": {"heartbeat": {"period_ms": 33}}}}},
        )
        prefix = "app.pulse.heartbeat."
        self.assertEqual(result.menu[prefix + "cycles"]["source"], "application")
        self.assertEqual(result.menu[prefix + "cycles"]["value"], 2)
        self.assertEqual(result.menu[prefix + "duty_percent"]["source"], "preset")
        self.assertEqual(result.menu[prefix + "period_ms"]["source"], "preset")
        pulse = result.plan["images"]["app"]["instances"]["pulse"]
        self.assertEqual(pulse["heartbeat"]["derived"], {"high_ms": 9, "low_ms": 24})
        with self.assertRaisesRegex(ConfigError, "heartbeat.*activity|activity.*heartbeat"):
            self.resolve(images={"app": {"components": {"pulse": {"heartbeat": {"pin": "aux"}}}}})

    def test_runtime_overrides_are_local_to_one_image(self):
        shutil.copyfile(ROOT / "examples/dual/product.yaml", self.path)
        result = self.resolve(images={"hcpu": {"runtime": "rtx5"}})
        self.assertEqual(result.menu["hcpu.runtime"]["source"], "preset")
        self.assertEqual(result.plan["images"]["hcpu"]["runtime"], "rtx5")
        self.assertEqual(result.plan["images"]["lcpu"]["runtime"], "baremetal")
        with self.assertRaisesRegex(ConfigError, "lcpu cannot run"):
            self.resolve(images={"lcpu": {"runtime": "rtx5"}})

    def test_custom_entry_requires_a_baremetal_runtime_after_overrides(self):
        product = read_yaml(self.path)
        del product["images"]["app"]["components"]["app_entry"]
        self.path.write_text(json.dumps(product))
        result = self.resolve(images={"app": {"runtime": "baremetal"}})
        self.assertEqual(result.plan["images"]["app"]["runtime"], "baremetal")
        with self.assertRaisesRegex(ConfigError, "needs an entry component"):
            self.resolve(images={"app": {"runtime": "rtx5"}})

    def test_invalid_or_structural_overrides_are_rejected(self):
        for overrides in [
            {"defaults": {"absent": {}}},
            {"defaults": {"startup": {}}},
            {"defaults": {"pulse": {"cycles": 0}}},
            {"board": "nano", "defaults": {}},
            {"images": {"missing": {"runtime": "baremetal"}}},
            {"images": {"app": {"core": "hcpu"}}},
            {"images": {"app": {"components": {"other": {"x": {}}}}}},
            {"images": {"app": {"components": {"pulse": {"typo": {}}}}}},
            {"images": {"app": {"components": {"pulse": {"heartbeat": {"typo": 2}}}}}},
        ]:
            with self.subTest(overrides=overrides), self.assertRaises(ConfigError):
                self.resolve(**overrides)

    def test_lookup_requires_an_existing_local_yaml_file(self):
        (self.configs / "alias.yaml").symlink_to(self.path)
        (self.configs / "broken.yaml").write_text("format: [")
        for name in (
            "../product",
            str(self.path.with_suffix("")),
            "debug\n",
            "missing",
            "alias",
            "broken",
        ):
            with self.subTest(name=name), self.assertRaises(ConfigError):
                self.resolver.resolve(self.path, preset=name)

    def test_bundle_verification_checks_the_selected_preset(self):
        plan = self.resolver.resolve(self.path, preset="debug").plan
        for suffix in ("manifest.json", "plan.json", "bin"):
            (self.folder / f"firmware.{suffix}").write_bytes(b"{}")
        with patch("tools.project.unpack", return_value=(plan, {})):
            built_product(self.path, self.folder, preset="debug")
            with self.assertRaisesRegex(ConfigError, "plans differ"):
                built_product(self.path, self.folder, preset="release")
