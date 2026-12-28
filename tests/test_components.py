"""Cross-repository components and physical ownership under reconfiguration."""

import contextlib
import io
import json
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.config import ROOT, ConfigError, Resolver, read_yaml, validate
from tools.menu import menu
from tools.project import Product, create_project
from tools.resources import Resources


class ContractsTest(unittest.TestCase):
    def setUp(self):
        sandbox = tempfile.TemporaryDirectory()
        self.addCleanup(sandbox.cleanup)
        self.root = Path(sandbox.name)
        self.product = ROOT / "examples/freertos/product.yaml"

    def test_independent_project(self):
        path = self.root / "my board"
        with contextlib.redirect_stdout(io.StringIO()):
            create_project(path, "gate")
        manifest = path / "components/gate/component.yaml"
        resolver = Resolver(contracts={"gate": manifest})
        answer = resolver.resolve(path / "product.yaml")
        product = Product.locate(str(path))
        self.assertEqual(product.target, "//:firmware")
        self.assertEqual(Resolver().resolve(product.source).plan, answer.plan)
        self.assertEqual(Product.locate("dual").target, "//examples/dual:firmware")
        self.assertIn(manifest.resolve(), answer.inputs)
        self.assertEqual(
            answer.plan["images"]["app"]["components"]["gate"],
            {"target": "//components/gate:gate", "local": True},
        )
        self.assertEqual(answer.plan["owners"]["pin:P2"], "app.gate.status.output (ready)")
        self.assertEqual(answer.menu["app.gate.status.delay_ms"]["value"], 2)
        self.assertNotIn(str(path), json.dumps(answer.plan))
        with self.assertRaisesRegex(ConfigError, "already exists"):
            create_project(path, "gate")

        data = read_yaml(path / "product.yaml")
        data["images"]["app"]["components"]["gate"]["status"]["pin"] = "probe"
        with self.assertRaisesRegex(ConfigError, r"app.pulse.heartbeat.*app.gate.status"):
            resolver.resolve(path / "product.yaml", data)

    def test_coremark_optimization_is_scoped_to_the_benchmark(self):
        source = ROOT / "examples/sf32lb57_lcd_coremark/product.yaml"
        data = read_yaml(source)
        image = data["images"]["app"]
        bench = image["components"]["coremark"]["benchmark"]
        for mode, features in [("Ofast", ["coremark.fast"]), ("O3", []), ("Os", ["coremark.size"])]:
            bench["optimization"] = mode
            result = Resolver().resolve(source, data)
            self.assertEqual(result.plan["images"]["app"]["features"], features)
            self.assertEqual(result.menu["app.coremark.benchmark.optimization"]["value"], mode)
        bench["optimization"] = "-other-compiler-flag"
        with self.assertRaisesRegex(ConfigError, "optimization"):
            Resolver().resolve(source, data)
        bench["optimization"] = "O3"
        image["runtime"] = "freertos"
        with self.assertRaisesRegex(ConfigError, "bare-metal"):
            Resolver().resolve(source, data)

    def test_serial_timeout_is_a_host_setting(self):
        source = ROOT / "examples/sf32lb57_lcd_coremark/product.yaml"
        data = read_yaml(source)
        resolved = Resolver().resolve(source, data)
        self.assertEqual(resolved.run_timeout_s, 100)
        del data["run_timeout_s"]
        default = Resolver().resolve(source, data)
        self.assertIsNone(default.run_timeout_s)
        self.assertEqual(default.plan, resolved.plan)
        data["run_timeout_s"] = 0
        with self.assertRaisesRegex(ConfigError, "run_timeout_s"):
            Resolver().resolve(source, data)

    def test_direct_image_selects_libraries_without_empty_manifests(self):
        source = ROOT / "examples/direct/product.yaml"
        result = Resolver().resolve(source)
        image = result.plan["images"]["app"]
        self.assertEqual(image["instances"], {})
        for kind in ("cmsis", "gpio", "delay"):
            self.assertEqual(image["components"][kind], {"target": f"//components/{kind}:{kind}"})
            self.assertIn(ROOT / f"components/{kind}/BUILD.bazel", result.inputs)
        self.assertNotIn("app_entry", image["components"])
        self.assertNotIn(ROOT / "components/ble_host/component.yaml", result.inputs)

    def test_component_scope_and_stateless_contract(self):
        data = read_yaml(self.product)
        selected = data["images"]["app"]["components"]
        selected["helpers"] = {}
        source = self.root / "product.yaml"
        with self.assertRaisesRegex(ConfigError, "helpers: unknown component"):
            Resolver().resolve(source, data)
        package = self.root / "components/helpers"
        package.mkdir(parents=True)
        (package / "BUILD.bazel").write_text('cc_library(name = "helpers")\n')
        result = Resolver().resolve(source, data)
        self.assertEqual(
            result.plan["images"]["app"]["components"]["helpers"],
            {"target": "//components/helpers:helpers", "local": True},
        )
        selected["helpers"] = {"invalid": {}}
        with self.assertRaisesRegex(ConfigError, "helpers: component has no instances"):
            Resolver().resolve(source, data)
        selected.pop("helpers")
        selected["console"] = {}
        with self.assertRaisesRegex(ConfigError, "console: component needs an instance"):
            Resolver().resolve(source, data)
        selected.pop("console")
        package.rename(package.with_name("startup"))
        with self.assertRaisesRegex(ConfigError, "startup: component conflicts"):
            Resolver().resolve(source, data)

    def test_disabling_last_instance_drops_the_direct_target(self):
        data = read_yaml(self.product)
        for item in data["images"]["app"]["components"]["pulse"].values():
            item["enabled"] = False
        result = Resolver().resolve(self.product, data)
        image = result.plan["images"]["app"]
        self.assertNotIn("pulse", image["components"])
        self.assertNotIn("pulse", image["instances"])
        self.assertEqual(image["features"], [])
        self.assertIn("app.pulse.heartbeat.enabled", result.menu)

    def test_image_entry_and_layout_must_be_unambiguous(self):
        source = ROOT / "examples/sf32lb57_lcd_gatt/product.yaml"
        for name, additions, removed, reason in [
            ("app", {}, "startup", "one linker layout"),
            ("app", {}, "app_entry", "needs an entry"),
            ("lcpu", {"startup": {}}, None, "one linker layout"),
            ("lcpu", {"startup": {}}, "ble_controller", "incompatible with ROM"),
        ]:
            data = read_yaml(source)
            selected = data["images"][name]["components"]
            if removed:
                del selected[removed]
            selected.update(additions)
            with (
                self.subTest(name=name, reason=reason),
                self.assertRaisesRegex(ConfigError, reason),
            ):
                Resolver().resolve(source, data)

    def test_image_rejects_multiple_entry_points(self):
        source = ROOT / "examples/sf32lb57_lcd_lvgl/product.yaml"
        data = read_yaml(source)
        data["images"]["app"]["components"]["bootloader"] = {}
        with self.assertRaisesRegex(ConfigError, "multiple entry"):
            Resolver().resolve(source, data)

    def test_link_metadata_rejects_path_escape_and_duplicate_registries(self):
        source = self.root / "product.yaml"
        package = self.root / "components/plugin"
        package.mkdir(parents=True)
        (package / "BUILD.bazel").write_text('cc_library(name = "plugin")\n')
        data = read_yaml(self.product)
        data["images"]["app"]["components"]["plugin"] = {}
        for link, reason in [
            ({"entry": "../escape.c"}, "entry"),
            ({"target": "@other//:foo"}, "target"),
            ({"rom_lists": ["records"], "ram_lists": ["records"]}, "linker list records"),
        ]:
            (package / "component.yaml").write_text(json.dumps({"format": 1, "link": link}))
            with self.subTest(link=link), self.assertRaisesRegex(ConfigError, reason):
                Resolver().resolve(source, data)

    def test_controller_owns_the_rom_entry_and_host_owns_its_registries(self):
        source = ROOT / "examples/sf32lb57_lcd_gatt/product.yaml"
        images = Resolver().resolve(source).plan["images"]
        self.assertTrue(images["app"]["xip"])
        self.assertFalse(images["bootloader"]["xip"])
        self.assertFalse(images["lcpu"]["xip"])
        self.assertEqual(set(images["bootloader"]["components"]), {"startup", "bootloader"})
        self.assertEqual(set(images["lcpu"]["components"]), {"ble_controller"})
        controller = images["lcpu"]["components"]["ble_controller"]
        self.assertEqual(controller["entry"], "//components/ble_controller:lcpu.c")
        self.assertEqual(controller["layout"], "//components/ble_controller:patch.ld.tpl")
        host = images["app"]["components"]["ble_host"]
        self.assertIn("bt_gatt_service_static", host["rom_lists"])
        self.assertEqual(host["ram_lists"], ["net_buf_pool"])

    def test_builtin_contract_cannot_be_shadowed(self):
        with self.assertRaisesRegex(ConfigError, "pulse: component conflicts"):
            Resolver(contracts={"pulse": self.root / "other.yaml"}).resolve(self.product)

    def test_independent_sf32lb57_lcd_app(self):
        path = self.root / "lcd"
        with contextlib.redirect_stdout(io.StringIO()):
            create_project(path, "sf32lb57_lcd")
        self.assertEqual(
            (path / "main.c").read_bytes(), (ROOT / "components/blink/main.c").read_bytes()
        )
        self.assertFalse((path / "defs.bzl").exists())
        reference = Resolver().resolve(Product.locate("sf32lb57_lcd").source).plan
        product = Product.locate(str(path))
        self.assertEqual(Resolver().resolve(product.source).plan, reference)
        with contextlib.redirect_stdout(io.StringIO()):
            menu(product.source, ["app.runtime=rtx5"], False, True)
        self.assertEqual(
            Resolver().resolve(product.source).plan["images"]["app"]["runtime"], "rtx5"
        )
        self.assertEqual(Resolver().resolve(Product.locate("sf32lb57_lcd").source).plan, reference)

    def test_local_schema_refs_and_no_network_fetch(self):
        schema = {
            "$defs": {"positive": {"type": "integer", "minimum": 1}},
            "$ref": "#/$defs/positive",
        }
        validate(1, schema, "test")
        with self.assertRaisesRegex(ConfigError, "minimum"):
            validate(0, schema, "test")
        with self.assertRaisesRegex(ConfigError, "unresolved JSON Schema reference"):
            validate(1, {"$ref": "https://example.invalid/contract"}, "test")

    def test_conditional_dma_claims_and_aliases(self):
        shutil.copytree(ROOT / "components", self.root / "components")
        board_file = self.root / "components/boards/sf32lb57-lcd/board.yaml"
        board = read_yaml(board_file)
        for alias in ("uart_tx", "spi_rx"):
            board["bindings"][alias] = {
                "kind": "dma",
                "id": "dma1.ch2",
                "cores": ["hcpu", "lcpu"],
                "value": 2,
            }
        board_file.write_text(json.dumps(board))
        manifest = self.root / "transfer.yaml"
        manifest.write_text("""
format: 1
schema:
  type: object
  additionalProperties: false
  required: [use_dma, channel]
  properties:
    use_dma: {type: boolean, default: false}
    channel: {type: string}
features:
  dma: cfg.use_dma
claims:
  transfer: {kind: dma, bind: cfg.channel, when: cfg.use_dma}
""")
        product = ROOT / "examples/dual/product.yaml"
        data = read_yaml(product)
        hcpu = data["images"]["hcpu"]["components"]
        lcpu = data["images"]["lcpu"]["components"]
        hcpu["stream"] = {"console": {"use_dma": True, "channel": "uart_tx"}}
        lcpu["stream"] = {"flash": {"channel": "spi_rx"}}
        resolver = Resolver(self.root, contracts={"stream": manifest})
        result = resolver.resolve(product, data).plan
        self.assertIn("stream.dma", result["images"]["hcpu"]["features"])
        self.assertNotIn("stream.dma", result["images"]["lcpu"]["features"])
        self.assertEqual(result["owners"]["dma:dma1.ch2"], "hcpu.stream.console.transfer (uart_tx)")
        lcpu["stream"]["flash"]["use_dma"] = True
        with self.assertRaisesRegex(
            ConfigError, r"dma1.ch2.*lcpu.stream.flash.*hcpu.stream.console"
        ):
            resolver.resolve(product, data)
        hcpu["stream"]["console"]["use_dma"] = False
        self.assertIn(
            "lcpu.stream.flash",
            resolver.resolve(product, data).plan["owners"]["dma:dma1.ch2"],
        )

    def test_bad_board_views_and_pin_identity(self):
        for updates in ({"id": "another_name"}, {"value": 99}):
            board = Resolver().profile("lab")
            board["bindings"]["alias"] = {**board["bindings"]["probe"], **updates}
            with self.assertRaisesRegex(ConfigError, "inconsistent pin"):
                Resources(board, 0x10000)
        board = Resolver().profile("lab")
        board["memory"]["ssram1"]["views"]["main"] = 0x10001000
        with self.assertRaisesRegex(ConfigError, "window.main conflict"):
            Resources(board, 0x10000)

    def test_menu_does_not_overwrite_a_concurrent_edit(self):
        path = self.root / "product.yaml"
        path.write_bytes(self.product.read_bytes())
        other = self.product.read_text() + "# edited from a second terminal\n"

        def finish(_prompt):
            path.write_text(other)
            return "save"

        with (
            patch("builtins.input", side_effect=finish),
            contextlib.redirect_stdout(io.StringIO()),
            self.assertRaisesRegex(ConfigError, "changed while editing"),
        ):
            menu(path, ["app.pulse.heartbeat.period_ms=40"], True, False)
        self.assertEqual(path.read_text(), other)
        self.assertEqual(list(self.root.iterdir()), [path])
