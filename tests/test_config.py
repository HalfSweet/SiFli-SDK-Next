import contextlib
import io
import json
import tempfile
import unittest
from copy import deepcopy
from pathlib import Path
from unittest.mock import patch

from jsonschema import Draft202012Validator

from tools.config import ROOT, SCHEMA, ConfigError, Resolver, evaluate, merge, read_yaml
from tools.menu import menu
from tools.resources import Resources


def example(name):
    return ROOT / "examples" / name / "product.yaml"


def resolve_sram_change(path, name, field, **changes):
    """Exercise the same resource checks through a project-local SRAM layout."""
    product = read_yaml(path)
    plan = Resolver().resolve(path, mode="sram").plan
    layout = {"format": 1, "bundle_size": plan["bundle_size"], "images": {}}
    for image, resolved in plan["images"].items():
        spans = {k: resolved[k].copy() for k in ("slot", "code", "ram")}
        for key in ("code", "ram"):
            spans[key].pop("origin")
        layout["images"][image] = spans
    layout["images"][name][field].update(changes)
    with tempfile.TemporaryDirectory() as directory:
        project = Path(directory)
        (project / "sram.yaml").write_text(json.dumps(layout))
        return Resolver().resolve(project / "product.yaml", product, mode="sram")


class ConfigTests(unittest.TestCase):
    def setUp(self):
        self.path = example("freertos")
        self.product = read_yaml(self.path)
        self.images = self.product["images"]
        self.heartbeat = self.images["app"]["components"]["pulse"]["heartbeat"]

    def resolve(self):
        return Resolver().resolve(self.path, self.product)

    def test_schemas(self):
        Draft202012Validator.check_schema(SCHEMA)
        for name in (
            "bare",
            "freertos",
            "dual",
            "nano",
            "rtx",
            "direct",
            "sf32lb57_lcd",
            "sf32lb57_lcd_flash",
            "sf32lb57_lcd_ble",
        ):
            result = Resolver().resolve(example(name))
            pulse = ROOT / "components/pulse/component.yaml"
            if name == "direct":
                self.assertNotIn(pulse, result.inputs)
                self.assertNotIn(ROOT / "components/gpio_out/component.yaml", result.inputs)
            else:
                self.assertIn(pulse, result.inputs)
            self.assertNotIn(str(ROOT), json.dumps(result.plan))

    def test_board_plan_inputs_only_track_selected_metadata(self):
        boards = ROOT / "components/boards"
        for product, mode, expected in (
            ("bare", None, {"lab/board.yaml"}),
            ("nano", None, {"nano/board.yaml"}),
            ("sf32lb57_lcd", None, {"sf32lb57-lcd/board.yaml", "sf32lb57-lcd/ptab.yaml"}),
            ("sf32lb57_lcd", "sram", {"sf32lb57-lcd/board.yaml"}),
            ("sf32lb58_core_coremark", None, {"sf32lb58-core/board.yaml"}),
            ("minimal", None, set()),
        ):
            with self.subTest(product=product, mode=mode):
                result = Resolver().resolve(example(product), mode=mode)
                self.assertEqual(
                    {path for path in result.inputs if path.is_relative_to(boards)},
                    {boards / name for name in expected},
                )

    def test_exact_parts_and_board_selection(self):
        path = example("minimal")
        data = read_yaml(path)
        for part, soc, model in (
            ("SF32LB52JUD6", "sf32lb52x", "SF32LB52_X"),
            ("sf32lb520u36", "sf32lb52x", "SF32LB52x"),
            ("SF32LB57GYD7N6", "sf32lb57x", "SF32LB57x"),
            ("SF32BPRTUN3N6", "sf32lb57x", "SF32LB57x"),
            ("SF32LB586VDD36", "sf32lb58x", "SF32LB58x"),
        ):
            with self.subTest(part=part):
                result = Resolver().resolve(path, {**data, "part": part})
                plan = result.plan
                self.assertEqual(
                    (plan["board"], plan["part"], plan["soc"]), (None, part.lower(), soc)
                )
                self.assertEqual(plan["silicon"]["model"], model)
                self.assertEqual(plan["silicon"]["part_number"], part.upper())
                self.assertEqual(plan["owners"], {})
                self.assertNotIn("ptab", plan)
                self.assertFalse(any(p.name == "board.yaml" for p in result.inputs))
                self.assertIn(ROOT / f"components/soc/{soc}/platform.yaml", result.inputs)
                self.assertEqual(
                    plan["images"]["app"]["code"]["origin"],
                    0x20000000 if soc == "sf32lb52x" else 0x20010000,
                )

        part_plan = Resolver().resolve(path, data).plan
        del data["part"]
        data["board"] = "sf32lb57-lcd"
        board_plan = Resolver().resolve(path, data).plan
        self.assertEqual(board_plan["part"], part_plan["part"])
        self.assertEqual(board_plan["owners"], {})
        self.assertEqual(board_plan["mode"], "xip")
        self.assertIn("bootloader", board_plan["images"])
        sram = Resolver().resolve(path, data, mode="sram").plan
        self.assertEqual(sram["images"], part_plan["images"])
        self.assertEqual(
            part_plan["silicon"]["installed_memory"], board_plan["silicon"]["installed_memory"]
        )
        self.assertIn(
            {"mpi": "mpi2", "type": "nor", "size": 16 << 20},
            part_plan["silicon"]["installed_memory"],
        )
        self.assertNotIn("mpi2", part_plan["silicon"]["memory"])
        self.assertIn("mpi2", board_plan["silicon"]["memory"])

    def test_board_extensions_preserve_platform_owned_resources(self):
        base = {"format": 1, "soc": "sf32lb57x", "part": "sf32lb57gyd7n6"}
        for change in (
            {"cores": {"hcpu": {"clock_hz": 123}}},
            {"cores": {"other": {}}},
            {"cores": {"hcpu": {"dma_masters": {"hp_sram": ["lcdc"]}}}},
            {"memory": {"hp_sram": {"source": "mpi1"}}},
            {
                "bindings": {
                    "spi1": {"kind": "peripheral", "id": "SPI2", "cores": ["hcpu"], "value": 2}
                }
            },
        ):

            def load(path, overlay=change):
                return {**base, **overlay} if path.name == "board.yaml" else read_yaml(path)

            with (
                self.subTest(change=change),
                patch("tools.config.read_yaml", load),
                self.assertRaises(ConfigError),
            ):
                Resolver().profile("custom")

    def test_invalid_target_selection(self):
        path = example("minimal")
        data = read_yaml(path)
        del data["part"]
        for selection in (
            {},
            {"board": "sf32lb57-lcd", "part": "sf32lb57gyd7n6"},
            {"part": "sf32lb57x"},
            {"part": "sf32lb57unknown"},
            {"part": "sf32lb52jud6\nboard: nano"},
        ):
            with self.subTest(selection=selection), self.assertRaises(ConfigError):
                Resolver().resolve(path, {**data, **selection})
        path = example("sf32lb57_lcd_flash")
        data = read_yaml(path)
        del data["board"]
        data["part"] = "sf32lb57gyd7n6"
        with self.assertRaisesRegex(ConfigError, "XIP requires a board"):
            Resolver().resolve(path, data, mode="xip")

    def test_sf32lb57_lcd_logical_outputs_are_independent_of_runtime(self):
        path = example("sf32lb57_lcd")
        product = read_yaml(path)
        result = Resolver().resolve(path)
        app = result.plan["images"]["app"]
        self.assertEqual(app["runtime"], "freertos")
        self.assertEqual(result.menu["app.runtime"]["source"], "default")
        self.assertNotIn("pin:PA18", result.plan["owners"])
        self.assertNotIn("peripheral:I2C1", result.plan["owners"])
        self.assertEqual(result.plan["owners"]["pin:LED.BLUE"], "app.pulse.blue.output (blue)")
        for runtime in ("baremetal", "rtx5"):
            product["images"]["app"]["runtime"] = runtime
            alternative = Resolver().resolve(path, product).plan
            self.assertEqual(alternative["owners"], result.plan["owners"])
            stack = 16384 if runtime == "baremetal" else 4096
            self.assertEqual(
                alternative["images"]["app"], {**app, "runtime": runtime, "main_stack": stack}
            )

    def test_nano_sht30_runtime_presets(self):
        path = example("nano_sht30")
        base = Resolver().resolve(path).plan
        app = base["images"]["app"]
        self.assertEqual((base["board"], base["part"]), ("nano", "sf32lb52jud6"))
        self.assertEqual((app["core"], app["runtime"]), ("hcpu", "baremetal"))
        for runtime in ("baremetal", "freertos", "rtx5"):
            with self.subTest(runtime=runtime):
                result = Resolver().resolve(path, preset=runtime)
                self.assertEqual(result.menu["app.runtime"]["source"], "preset")
                stack = 16384 if runtime == "baremetal" else 4096
                self.assertEqual(
                    result.plan["images"]["app"], {**app, "runtime": runtime, "main_stack": stack}
                )
                self.assertEqual(result.plan["owners"], base["owners"])

    def test_sf32lb57_lcd_protects_bus_and_reserved_sram(self):
        board = Resolver().board("sf32lb57-lcd")
        board["fixed"] = {"status_bus": {"pin": ["PA22"], "peripheral": ["I2C1"]}}
        board["bindings"]["debug"] = {"kind": "pin", "id": "PA22", "cores": ["hcpu"], "value": 22}
        resources = Resources(board, 65536)
        with self.assertRaisesRegex(ConfigError, "pin:PA22.*app.debug.*board.fixed.status_bus"):
            resources.bind("debug", "pin", "hcpu", "app.debug")
        board["fixed"]["other_bus"] = {"peripheral": ["I2C1"]}
        with self.assertRaisesRegex(
            ConfigError, "I2C1.*board.fixed.other_bus.*board.fixed.status_bus"
        ):
            Resources(board, 65536)
        for offset, name in [(0, "rom_scratch"), (0x70000, "ipc")]:
            path = example("sf32lb57_lcd")
            with self.assertRaisesRegex(ConfigError, "app.code.*board.reserved." + name):
                resolve_sram_change(path, "app", "code", offset=offset, size=0x10000)

    def test_defaults_and_derivation(self):
        result = self.resolve()
        self.assertEqual(result.plan["images"]["app"]["runtime"], "freertos")
        menu_values = result.menu
        for path, value, source in [
            ("heartbeat.duty_percent", 50, "component"),
            ("heartbeat.period_ms", 10, "application"),
            ("activity.period_ms", 20, "application"),
        ]:
            item = menu_values["app.pulse." + path]
            self.assertEqual((item["value"], item["source"]), (value, source))
        nano = Resolver().resolve(example("nano"))
        period = nano.menu["app.pulse.heartbeat.period_ms"]
        self.assertEqual((period["value"], period["source"]), (1000, "application"))
        self.heartbeat.update(period_ms=33, duty_percent=30)
        resolved = self.resolve().plan["images"]["app"]["instances"]["pulse"]["heartbeat"]
        self.assertEqual(resolved["derived"], {"high_ms": 9, "low_ms": 24})

    def test_map_merge_and_list_replacement(self):
        base = {"x": {"a": 1, "b": [1, 2]}, "flag": True}
        changed = merge(base, {"x": {"b": []}, "flag": False})
        self.assertEqual(changed, {"x": {"a": 1, "b": []}, "flag": False})
        self.assertEqual(base["x"]["b"], [1, 2])

    def test_unsupported_kernel_no_silent_fallback(self):
        path = example("dual")
        data = read_yaml(path)
        del data["images"]["lcpu"]["runtime"]
        with self.assertRaisesRegex(ConfigError, "lcpu cannot run freertos"):
            Resolver().resolve(path, data)

    def test_disabled_instance_keeps_only_toggle_and_releases_pin(self):
        self.heartbeat.update(enabled=False, pin="aux")
        result = self.resolve()
        self.assertEqual(
            [k for k in result.menu if ".heartbeat." in k], ["app.pulse.heartbeat.enabled"]
        )
        self.assertNotIn("pin:P0", result.plan["owners"])
        self.assertNotIn("heartbeat", result.plan["images"]["app"]["instances"]["pulse"])

    def test_feature_union_is_per_image(self):
        self.heartbeat["trace"] = False
        self.assertNotIn("app.pulse.heartbeat.rising_only", self.resolve().menu)
        self.assertEqual(self.resolve().plan["images"]["app"]["features"], ["pulse.trace"])
        self.images["app"]["components"]["pulse"]["activity"]["enabled"] = False
        images = self.resolve().plan["images"]
        self.assertEqual(images["app"]["features"], [])
        images = Resolver().resolve(example("dual")).plan["images"]
        self.assertEqual(images["hcpu"]["features"], ["pulse.trace"])
        self.assertEqual(images["lcpu"]["features"], [])

    def test_conflict_names_both_owners(self):
        self.images["app"]["components"]["pulse"]["activity"]["pin"] = "probe"
        with self.assertRaisesRegex(
            ConfigError, r"pin:P0.*app.pulse.heartbeat.*app.pulse.activity"
        ):
            self.resolve()

    def test_preset_cannot_enable_unavailable_service(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "product.yaml"
            path.write_bytes(example("nano").read_bytes())
            configs = path.parent / "configs"
            configs.mkdir()
            (configs / "debug.yaml").write_text("format: 1\ndefaults: {pulse: {trace: true}}\n")
            with self.assertRaisesRegex(ConfigError, "text_log"):
                Resolver().resolve(path, preset="debug")

    def test_type_bounds_typos_and_unknown_resources(self):
        for config, pattern in [
            ({"cycles": True}, "integer"),
            ({"cycles": 0}, "minimum"),
            ({"cycle": 2}, "cycle"),
            ({"period_ms": 2, "duty_percent": 10}, "high_ms"),
            ({"pin": "not_wired"}, "unknown pin"),
            ({"enabled": False, "cycels": 2}, "cycels"),
        ]:
            with self.subTest(config=config), self.assertRaisesRegex(ConfigError, pattern):
                self.images["app"]["components"]["pulse"]["heartbeat"] = config
                self.resolve()

    def test_bad_cel_is_not_truthy(self):
        for expr in ("1", '"yes"', "missing.field", "1 / 0", "cfg.(", "derived.future"):
            with self.subTest(expr=expr), self.assertRaisesRegex(ConfigError, "CEL"):
                evaluate(expr, {"cfg": {}, "derived": {}}, "component.check", bool)

    def test_reserved_memory_overlap(self):
        path = example("nano")
        with self.assertRaisesRegex(ConfigError, r"app.ram.*board.reserved.mailbox"):
            resolve_sram_change(path, "app", "ram", size=0x3FC10)

    def test_lcpu_cannot_use_hcpu_rgb(self):
        resources = Resources(Resolver().board("sf32lb57-lcd"), None)
        with self.assertRaisesRegex(ConfigError, "lcpu cannot access pin blue"):
            resources.bind("blue", "pin", "lcpu", "lcpu.gpio.led")

    def test_cross_core_memory_alias(self):
        path = example("dual")
        with self.assertRaisesRegex(ConfigError, "memory.hp_sram.*lcpu.code.*hcpu.code"):
            resolve_sram_change(path, "lcpu", "code", region="hp_sram", offset=0x10000)

    def test_sf32lb57_lcd_heap_size_and_activation(self):
        path = example("sf32lb57_lcd_memory")
        product = read_yaml(path)
        memory = product["images"]["app"]["components"]["memory"]
        for size in (0, 2048, 8193, 2**32):
            memory["main"]["size"] = size
            with self.subTest(size=size), self.assertRaisesRegex(ConfigError, "app.memory.main"):
                Resolver().resolve(path, product)
        memory["main"] = {"size": 8192, "enabled": False}
        plan = Resolver().resolve(path, product).plan
        self.assertNotIn("memory", plan["images"]["app"]["components"])

    def test_default_heap(self):
        path = example("minimal")

        def resolve(memory=None, **image):
            product = read_yaml(path)
            product["images"]["app"].update(image)
            if memory is not None:
                product["images"]["app"]["components"]["memory"] = memory
            return Resolver().resolve(path, product)

        result = resolve()
        app = result.plan["images"]["app"]
        self.assertEqual(app["instances"]["memory"]["heap"]["placement"]["size"], "auto")
        self.assertEqual((app["auto_heap"], app["main_stack"]), (True, 16384))
        self.assertEqual(result.menu["app.memory.heap.size"]["source"], "component")
        # A configured SRAM heap replaces the default, and a disabled one removes it.
        app = resolve({"small": {"size": 8192}}).plan["images"]["app"]
        self.assertEqual(list(app["instances"]["memory"]), ["small"])
        self.assertEqual((app["auto_heap"], app["main_stack"]), (False, 2048))
        app = resolve({"heap": {"enabled": False}}).plan["images"]["app"]
        self.assertNotIn("memory", app["components"])
        self.assertEqual(resolve(main_stack=8192).plan["images"]["app"]["main_stack"], 8192)
        with self.assertRaisesRegex(ConfigError, "only one SRAM heap"):
            resolve({"first": {}, "second": {}})
        # A custom entry sets up its own memory.
        plan = Resolver().resolve(example("direct")).plan
        self.assertNotIn("memory", plan["images"]["app"]["components"])

    def test_psram_ownership_and_alignment(self):
        path = example("sf32lb57_lcd_psram")
        product = read_yaml(path)
        plan = Resolver().resolve(path).plan
        self.assertEqual(plan["owners"]["peripheral:MPI1"], "app.psram.primary.controller (mpi1)")
        self.assertEqual(
            plan["owners"]["peripheral:HCPU.MPU"], "app.mpu.policy.controller (hcpu_mpu)"
        )
        image = plan["images"]["app"]
        policy = image["instances"]["mpu"]["policy"]
        self.assertEqual(
            policy["regions"][-2:],
            [
                {"base": 0x60000000, "size": 15 << 20, "attr": "write_back"},
                {"base": 0x60F00000, "size": 1 << 20, "attr": "uncached"},
            ],
        )
        self.assertEqual(image["dma_grants"][-1]["base"], 0x60F00000)
        app = product["images"]["app"]
        psram = app["components"]["psram"]
        psram["other"] = {"controller": "mpi1"}
        with self.assertRaisesRegex(ConfigError, "MPI1 conflict"):
            Resolver().resolve(path, product)
        del psram["other"]
        with self.assertRaisesRegex(ConfigError, "unavailable during C startup"):
            resolve_sram_change(path, "app", "ram", region="mpi1_psram", offset=0)

    def test_heap_policy_errors(self):
        path = example("sf32lb57_lcd_psram")
        for heap, field, value, error in (
            ("display", "size", 0, "size"),
            ("display", "size", 8200, "32-byte"),
            ("display", "size", 15 << 20, "exceed"),
            ("display", "size", "auto", "ambiguous"),
            ("display", "region", "absent", "missing active"),
            ("display", "allocator", "external", "incompatible"),
            ("display", "masters", ["epic"], "does not grant"),
            ("display", "cache", "write_back", "uncached"),
            ("external", "reserved", True, "uncached"),
            ("internal", "cache", "write_back", "uncached access"),
            ("internal", "masters", [], "inherits DMA masters"),
        ):
            product = read_yaml(path)
            product["images"]["app"]["components"]["memory"][heap][field] = value
            with self.subTest(field=field, value=value), self.assertRaisesRegex(ConfigError, error):
                Resolver().resolve(path, product)
        product = read_yaml(path)
        components = product["images"]["app"]["components"]
        components["mpu"]["policy"]["data_cache"] = False
        with self.assertRaisesRegex(ConfigError, "write-back heaps require"):
            Resolver().resolve(path, product)
        del components["mpu"]
        with self.assertRaisesRegex(ConfigError, "MPU policy"):
            Resolver().resolve(path, product)

    def test_nor_and_psram_share_one_policy(self):
        path = example("sf32lb57_lcd_coremark")
        product = read_yaml(path)
        components = product["images"]["app"]["components"]
        components["psram"] = {"primary": {"controller": "mpi1"}}
        components["memory"] = {"data": {"region": "primary", "size": "auto"}}
        app = Resolver().resolve(path, product).plan["images"]["app"]
        regions = app["instances"]["mpu"]["policy"]["regions"]
        self.assertEqual([r["attr"] for r in regions], ["nor", "sram", "sram", "write_back"])
        self.assertEqual(regions[0]["base"], 0x12000000)
        # Constants in XIP flash are readable through the S-bus alias only.
        flash = app["dma_grants"][1]
        self.assertEqual((flash["base"], flash["bus_offset"]), (0x12020000, 0x50000000))
        self.assertEqual((flash["masters"], flash["writable"]), (["gpdma1", "lcdc", "ezip"], False))

    def test_two_bank_silicon_schema_layout(self):
        # Exercise the actual dual-PSRAM part geometry with simulated controller
        # profiles. This test claims no electrical support for the EYBBN6 package.
        path = example("sf32lb57_lcd_psram")
        product = read_yaml(path)
        components = product["images"]["app"]["components"]
        components["psram"]["second"] = {"controller": "mpi2"}
        components["memory"]["bulk"] = {"region": "second", "size": "auto", "allocator": "external"}
        components["memory"]["pixels"] = {
            "region": "second",
            "size": 1 << 19,
            "cache": "uncached",
            "masters": ["lcdc"],
        }
        board = Resolver().profile("sf32lb57-lcd")
        board["part"] = "sf32lb57eybbn6"
        del board["nor"]
        board["memory"]["mpi2_psram"] = board["memory"].pop("mpi2_nor")
        board["bindings"]["mpi2"] = {
            "kind": "peripheral",
            "id": "MPI2",
            "cores": ["hcpu"],
            "value": 2,
        }
        cpu = board["cores"]["hcpu"]
        cpu["dma_masters"]["mpi2_psram"] = ["lcdc"]
        for i in (1, 2):
            board["psram_devices"][f"mpi{i}"] = {
                "region": f"mpi{i}_psram",
                "driver": "simulated",
                "clock_hz": i * 40000000,
            }

        with patch.object(Resolver, "profile", side_effect=lambda *a, **kw: deepcopy(board)):
            app = Resolver().resolve(path, product).plan["images"]["app"]
            instances = app["instances"]
            banks = instances["psram"]
            self.assertEqual(banks["primary"]["bank"]["size"], 4 << 20)
            self.assertEqual(banks["second"]["bank"]["base"], 0x62000000)
            heaps = instances["memory"]
            self.assertEqual(heaps["bulk"]["placement"]["size"], (4 << 20) - (1 << 19))
            self.assertEqual(heaps["external"]["placement"]["size"], 2 << 20)
            self.assertTrue(heaps["pixels"]["placement"]["reserved"])
            grants = [g for g in app["dma_grants"] if g["external"]]
            self.assertEqual(
                [(g["base"], g["masters"]) for g in grants],
                [(0x60300000, ["gpdma1"]), (0x62380000, ["lcdc"])],
            )
            cpu["mpu"]["slots"] = 5
            with self.assertRaisesRegex(ConfigError, "MPU needs 6 slots"):
                Resolver().resolve(path, product)
            cpu["mpu"]["slots"] = 12
            cpu["mpu"]["sram"][0]["size"] = 0x20000
            with self.assertRaisesRegex(ConfigError, "MPU SRAM windows must cover ram"):
                Resolver().resolve(path, product)
            cpu["mpu"]["sram"][0]["size"] = 0x280000
            board["reserved"]["other"] = {"region": "mpi2_psram", "offset": 32, "size": 64}
            with self.assertRaisesRegex(ConfigError, "app.psram.second.*board.reserved.other"):
                Resolver().resolve(path, product)

    def test_dma_grants_are_exclusive(self):
        for name in ("nano_dma", "sf32lb57_lcd_dma"):
            with self.subTest(product=name):
                path = example(name)
                owners = Resolver().resolve(path).plan["owners"]
                self.assertEqual(owners["dma:dma1.ch1"], "app.dma.first.lease (dma1_ch1)")
                self.assertEqual(owners["dma:dma1.ch5"], "app.dma.second.lease (dma1_ch5)")
                product = read_yaml(path)
                channels = product["images"]["app"]["components"]["dma"]
                channels["second"]["channel"] = "dma1_ch1"
                with self.assertRaisesRegex(ConfigError, "dma1.ch1.*app.dma.second.*app.dma.first"):
                    Resolver().resolve(path, product)
                channels["second"]["channel"] = "dma2_ch8"
                with self.assertRaisesRegex(ConfigError, "unknown dma binding"):
                    Resolver().resolve(path, product)

    def test_dma_grants_follow_soc_memory_policy(self):
        for name, masters, wrong in (
            ("nano_dma", ["dmac1", "extdma", "ezip"], "gpdma1"),
            ("sf32lb57_lcd_dma", ["gpdma1", "lcdc", "ezip"], "dmac1"),
        ):
            with self.subTest(product=name):
                path = example(name)
                product = read_yaml(path)
                heap = {"size": 4096, "masters": masters}
                product["images"]["app"]["components"]["memory"] = {"heap": heap}
                image = Resolver().resolve(path, product, mode="sram").plan["images"]["app"]
                self.assertEqual(
                    [(g["masters"], g["writable"]) for g in image["dma_grants"]],
                    [(masters, True), (masters, False)],
                )
                heap["masters"] = [wrong]
                with self.assertRaisesRegex(ConfigError, "inherits DMA masters"):
                    Resolver().resolve(path, product)

    def test_sf32lb57_lcd_spi_controller_is_exclusive(self):
        path = example("sf32lb57_lcd_spi")
        plan = Resolver().resolve(path).plan
        self.assertEqual(plan["owners"]["peripheral:SPI1"], "app.spi_master.test.controller (spi1)")
        product = read_yaml(path)
        product["images"]["app"]["components"]["spi_master"]["other"] = {
            "controller": "spi1",
            "loopback": True,
        }
        with self.assertRaisesRegex(ConfigError, "peripheral:SPI1 conflict"):
            Resolver().resolve(path, product)
        # C code and a component cannot both own a controller.
        self.assertEqual(plan["owners"]["peripheral:USART1"], "app.peripherals (uart1)")
        product = read_yaml(path)
        product["images"]["app"]["peripherals"].append("spi1")
        with self.assertRaisesRegex(ConfigError, "peripheral:SPI1 conflict"):
            Resolver().resolve(path, product)

    def test_spi_wiring_belongs_to_c(self):
        path = example("sf32lb57_lcd_spi")
        product = read_yaml(path)
        components = product["images"]["app"]["components"]
        bus = components["spi_master"]["test"]
        bus["loopback"] = False
        components["spi_device"] = {"a": {}, "b": {"mode": 3}}
        result = Resolver().resolve(path, product)
        instances = result.plan["images"]["app"]["instances"]
        self.assertEqual(set(instances["spi_master"]["test"]["bindings"]), {"controller"})
        self.assertEqual(instances["spi_device"]["b"]["config"]["mode"], 3)
        self.assertNotIn("pin:PA24", result.plan["owners"])
        self.assertNotIn("app.spi_master.test.sclk", result.menu)
        for instance, key in ((bus, "sclk"), (components["spi_device"]["a"], "cs")):
            instance[key] = "pad"
            with self.assertRaisesRegex(ConfigError, key):
                Resolver().resolve(path, product)
            del instance[key]

    def test_signal_claims_conflict_with_fixed_wiring(self):
        board = Resolver().board("sf32lb57-lcd")
        board["fixed"] = {"console": {"pin": ["PA18"]}, "status_bus": {"pin": ["PA22"]}}
        for pad, owner in (("PA18", "console"), ("PA22", "status_bus")):
            board["bindings"]["cs"] = {
                "kind": "pin",
                "id": pad,
                "cores": ["hcpu"],
                "value": int(pad[2:]),
                "signal": "GPIO",
                "route": {"select": 0, "pad": pad},
            }
            resources = Resources(board, None)
            with self.assertRaisesRegex(ConfigError, f"pin:{pad}.*device.cs.*board.fixed.{owner}"):
                resources.bind("cs", "pin", "hcpu", "device.cs", signal="GPIO")
        with self.assertRaisesRegex(ConfigError, "logical pin"):
            resources.bind("cs", "pin", "hcpu", "pulse.led")

    def test_physical_dma_channel_aliases(self):
        board = Resolver().board("sf32lb57-lcd")
        board["bindings"].update(
            {
                alias: {"kind": "dma", "id": "dma1.ch2", "cores": ["hcpu", "lcpu"], "value": 2}
                for alias in ("uart_tx", "spi_rx")
            }
        )
        resources = Resources(board, None)
        resources.bind("uart_tx", "dma", "hcpu", "hcpu.uart.console")
        with self.assertRaisesRegex(ConfigError, "dma1.ch2.*lcpu.spi.flash.*hcpu.uart.console"):
            resources.bind("spi_rx", "dma", "lcpu", "lcpu.spi.flash")

    def test_layout_boundaries(self):
        path = example("dual")
        for field, changes, pattern in [
            ("slot", {"offset": 0x3FFFC}, "bundle conflict"),
            ("slot", {"offset": 0x40004}, "exceeds"),
            ("code", {"region": "mpi2_nor", "offset": 0x10000}, "cannot access"),
            ("ram", {"offset": 0x1801, "size": 0x4000}, "aligned"),
            ("ram", {"size": 0x8000000}, "exceeds"),
            ("ram", {"offset": 0x17F0}, "memory.lp_sram conflict.*lcpu.ram.*lcpu.code"),
            ("ram", {"offset": 0x1810}, "lcpu.ram.*reserved.lp_mailbox"),
        ]:
            with (
                self.subTest(field=field, changes=changes),
                self.assertRaisesRegex(ConfigError, pattern),
            ):
                resolve_sram_change(path, "lcpu", field, **changes)

    def test_ambiguous_yaml_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "input.yaml"
            for value in ("x: 1\nx: 2", "x: &a [*a]", "1: x", "a: 1.1", "x: 2026-01-01"):
                with self.subTest(value=value), self.assertRaises(ConfigError):
                    path.write_text(value)
                    read_yaml(path)

    def test_menu_edits_dma_masters(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            path = Path(directory) / "product.yaml"
            path.write_text(example("sf32lb57_lcd_psram").read_text())
            key = "app.memory.display."
            with self.assertRaisesRegex(ConfigError, "does not grant"):
                menu(path, [key + 'masters=["epic"]'], False, True)
            menu(path, [key + "reserved=false", key + "masters=[]"], False, True)
            plan = Resolver().resolve(path).plan
            self.assertFalse(any(g["external"] for g in plan["images"]["app"]["dma_grants"]))
            menu(path, [key + 'masters=["lcdc"]'], False, True)
            self.assertEqual(Resolver().resolve(path).menu[key + "masters"]["value"], ["lcdc"])

    def test_menu_changes_preserve_comments_and_disabled_settings(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            path = Path(directory) / "product.yaml"
            original = "# user comment\n" + example("bare").read_text()
            path.write_text(original)
            key = "app.pulse.spare."
            menu(path, [key + "enabled=true"], False, False)
            self.assertEqual(path.read_text(), original)
            with self.assertRaises(ConfigError):
                menu(path, [key + "enabled=true", key + "pin=probe"], False, True)
            self.assertEqual(path.read_text(), original)
            menu(
                path,
                [key + "enabled=true", key + "period_ms=30", key + "enabled=false"],
                False,
                True,
            )
            self.assertIn("# user comment", path.read_text())
            self.assertNotIn(key + "period_ms", Resolver().resolve(path).menu)
            with patch("builtins.input", side_effect=[key + "enabled=true", "save"]):
                menu(path, [], True, False)
            self.assertEqual(Resolver().resolve(path).menu[key + "period_ms"]["value"], 30)
