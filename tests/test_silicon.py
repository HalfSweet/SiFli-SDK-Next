"""Hardware model, logical wiring and ptab v3 must agree before Bazel links."""

import copy
import tempfile
import unittest
from pathlib import Path

from ruamel.yaml import YAML

from components.ftab.format import TABLE_SIZE
from components.nor.layout import bind_partitions
from components.ptab.model import PtabV3
from components.ptab.resolve import resolve_ptab
from components.silicon_schema.model import DATABASE, SiliconSchema, models
from tools.config import ROOT, SCHEMA, ConfigError, Resolver, read_yaml, validate
from tools.resources import Resources

BOARD = ROOT / "components/boards/sf32lb57-lcd/board.yaml"
EXAMPLE = ROOT / "examples/sf32lb57_lcd_flash"
PART = "SF32LB57GYD7N6"


class SiliconTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.db = SiliconSchema("SF32LB57x")

    def test_missing_submodule_is_actionable(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaisesRegex(ConfigError, "git submodule update"):
                models(Path(folder))
            with self.assertRaisesRegex(ConfigError, "git submodule update"):
                SiliconSchema("SF32LB57x", Path(folder))

    def test_pins_matrix_and_errata(self):
        for signal, pad, number, select in (
            ("USART1_RXD", "PA18", "11", 1),
            ("USART1_TXD", "PA19", "10", 1),
            ("I2C1_SCL", "PA22", "74", 16),
            ("I2C1_SDA", "PA23", "73", 17),
        ):
            self.assertEqual(
                self.db.route(PART, pad, signal),
                {
                    "pad": pad,
                    "pin": number,
                    "select": select,
                },
            )
        self.assertEqual(self.db.route(PART, "PA18", "SWCLK")["select"], 2)
        dpi = self.db.route(PART, "PA22", "LCDC_DPI_CLK")
        self.assertEqual((dpi["select"], dpi["mode"], dpi["if_sel"]), (121, "DPI", 3))

    def test_sf32lb57_lcd_qfn80_pinout(self):
        pins = {pin["number"]: pin["pad"] for pin in self.db.variant(PART)["pins"]}
        self.assertEqual(len(pins), 81)
        self.assertEqual(len(set(pins.values())), len(pins))
        self.assertEqual(pins["2"], "NC")
        self.assertEqual(pins["6"], "VDDIOSB")
        self.assertEqual(pins["18"], "PA11")
        self.assertEqual(pins["27"], "PA57")
        self.assertEqual([pins[str(i)] for i in range(37, 41)], ["PA54", "PA53", "PA52", "PA51"])
        vsync = self.db.route(PART, "PA51", "LCDC_DPI_VSYNC")
        self.assertEqual((vsync["pin"], vsync["select"], vsync["mode"]), ("40", 123, "DPI"))
        # The planning database shares the same YAML anchor across these variants.
        sibling = self.db.route("SF32BPRTYB3N6", "PA52", "GPIO_A52")
        self.assertEqual(sibling["pin"], "40")
        self.assertEqual(self.db.route("SF32LB57EYBBN6", "PA51", "LCDC_SPI_CS")["pin"], "40")

    def test_pinr_and_package_selection(self):
        db = SiliconSchema("SF32LB52_X")
        signal = db.route("sf32lb52jud6", "PA41", "I2C1_SCL")
        self.assertEqual((signal["select"], signal["pinr"]), (4, {"offset": 0x48, "bits": [5, 0]}))
        with self.assertRaisesRegex(ConfigError, "unknown part"):
            db.variant(PART)
        with self.assertRaisesRegex(ConfigError, "bonded"):
            self.db.route("SF32LB573UB7N6", "PA51", "I2C1_SCL")
        with self.assertRaisesRegex(ConfigError, "cannot route"):
            self.db.route(PART, "PA22", "GPIO_A23")

    def test_installed_capacity_and_bus_views(self):
        regions = self.db.resolve_board(Resolver().profile("sf32lb57-lcd"))["memory"]
        ram = regions["hpsys_ram"]
        self.assertEqual(
            (ram["size"], ram["views"]), (0x80000, {"hcpu": 0x20000000, "lcpu": 0x2A000000})
        )
        lp = regions["lpsys_ram"]
        self.assertEqual(lp["size"], 0x6000)
        self.assertEqual(lp["views"], {"lcpu": 0x20400000})
        self.assertEqual(lp["code_views"], {"lcpu": 0x00400000})
        psram = regions["mpi1"]
        self.assertEqual(
            (psram["type"], psram["size"], psram["views"]["hcpu"]), ("psram", 0x1000000, 0x60000000)
        )
        self.assertEqual(self.db.mpi["mpi1"]["base"]["size"], 0x2000000)
        nor = regions["mpi2"]
        self.assertEqual(
            (nor["size"], nor["views"]["hcpu"], nor["sbus"]), (0x1000000, 0x12000000, 0x62000000)
        )
        self.assertEqual(self.db.mpi["mpi2"]["xip"]["size"], 0x2000000)
        with self.assertRaisesRegex(ConfigError, "missing"):
            self.db.memory(PART, "mpi3", ["hcpu"])

    def test_nor_outside_the_package(self):
        board = Resolver().profile("mosaico")
        plan = self.db.resolve_board(copy.deepcopy(board))
        nor = plan["memory"]["mpi3"]
        self.assertEqual((nor["size"], nor["views"]["hcpu"]), (0x1000000, 0x14000000))
        self.assertEqual([m["mpi"] for m in plan["installed_memory"]], ["mpi1", "mpi2"])
        board["memory"]["mpi1_psram"] = {"source": "mpi1", "type": "nor", "size": 0x1000000}
        with self.assertRaisesRegex(ConfigError, "already has a device on mpi1"):
            self.db.resolve_board(board)

    def test_invalid_board(self):
        board = Resolver().profile("sf32lb57-lcd")
        board["soc"] = "sf32lb52x"
        with self.assertRaisesRegex(ConfigError, "incompatible"):
            self.db.resolve_board(board)
        board = Resolver().profile("sf32lb57-lcd")
        board["memory"]["alias"] = {"source": "mpi2"}
        with self.assertRaisesRegex(ConfigError, "duplicate physical"):
            self.db.resolve_board(board)
        board = Resolver().profile("sf32lb57-lcd")
        board["fixed"] = {
            "console": {"signals": {"USART1_RXD": "PA18"}},
            "status_bus": {"signals": {"I2C1_SCL": "PA18"}},
        }
        self.db.resolve_board(board)
        with self.assertRaisesRegex(ConfigError, "PA18.*status_bus.*console"):
            Resources(board, None)

    def test_export_references_actual_pads(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "series.yaml"
            self.db.export(path)
            merged = YAML(typ="safe").load(path.read_text())
        variant = next(v for v in merged["variants"] if v["part_number"] == PART)
        p = next(p for p in variant["pins"] if p["number"] == "74")
        self.assertIs(p["pad"], merged["pads"]["PA22"])
        self.assertIn("I2C1_SCL", p["pad"]["functions"])
        self.assertEqual(variant["memory"][1]["size"], 0x1000000)

    def test_bazel_inputs(self):
        resolution = Resolver().resolve(EXAMPLE / "product.yaml")
        for relative in (
            "chips/SF32LB57x/chip.yaml",
            "common/ram/sf32lb57/ram.yaml",
            "common/mpi/sf32lb57/mpi.yaml",
            "common/pinmux/sf32lb57/pinmux.yaml",
            "common/schema/chip-series.schema.json",
        ):
            self.assertIn(DATABASE / relative, resolution.inputs)
        self.assertIn(DATABASE.parent / "errata/sf32lb57.yaml", resolution.inputs)
        self.assertIn(EXAMPLE / "ptab.yaml", resolution.inputs)
        self.assertIn(BOARD, resolution.inputs)
        self.assertIn(ROOT / "components/soc/sf32lb57x/platform.yaml", resolution.inputs)
        self.assertIn(BOARD.with_name("ptab.yaml"), resolution.inputs)
        self.assertIn(EXAMPLE / "ptab.overlay.yaml", resolution.inputs)
        self.assertNotIn(DATABASE / "chips/SF32LB58x/chip.yaml", resolution.inputs)


class PartitionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.board = Resolver().profile("sf32lb57-lcd")
        cls.db = SiliconSchema("SF32LB57x")
        cls.device = cls.db.resolve_board(cls.board)

    def setUp(self):
        self.product = read_yaml(EXAMPLE / "product.yaml")
        self.source = read_yaml(BOARD.with_name("ptab.yaml"))

    def resolve(self):
        resources = Resources(self.board, None)
        table = resolve_ptab(PtabV3("board", self.source, silicon=self.db))
        images = {
            "app": self.product["images"]["app"],
            "bootloader": {"core": "hcpu", "runtime": "baremetal"},
        }
        layout = bind_partitions(table, self.device, images, resources)
        return table, {
            n: resources.layout(n, dict(core="hcpu", **item)) for n, item in layout.items()
        }

    def test_derived_boot_layout_and_relocation(self):
        original = copy.deepcopy(self.source)
        table, images = self.resolve()
        self.assertEqual(self.source, original)
        boot = table["partitions"]["bootloader"]
        self.assertEqual((boot["address"], boot["xip_base"]), (0x12010000, 0x20020000))
        self.assertEqual(images["bootloader"]["code"]["origin"], boot["xip_base"])
        self.source["partitions"][1]["offset"] = 0x40000
        table, images = self.resolve()
        self.assertEqual(table["partitions"]["main"]["address"], 0x12040000)
        self.assertEqual(images["app"]["code"]["origin"], 0x12040000)
        self.assertEqual(images["app"]["slot"]["offset"], 0x40000)

    def test_table_requires_enough_erase_blocks_for_the_rom_format(self):
        erase = self.board["nor"]["erase_size"]
        blocks = (TABLE_SIZE + erase - 1) // erase
        table = {"name": "flash_table", "type": "ftab", "region": "mpi2", "offset": 0}
        self.source["partitions"].append(table)
        table["size"] = (blocks - 1) * erase
        with self.assertRaisesRegex(ConfigError, "room for all descriptors"):
            self.resolve()
        table["size"] = blocks * erase
        resolved, _ = self.resolve()
        self.assertEqual(resolved["partitions"]["flash_table"]["size"], table["size"])

    def test_overlap_and_capacity(self):
        for offset, reason in [
            (0x10000, "bootloader"),
            (0x8000, "calibration"),
            (0xFF0000, "exceeds"),
            (0x20004, "erase alignment"),
        ]:
            with self.subTest(offset=offset), self.assertRaisesRegex(ConfigError, reason):
                self.source["partitions"][1]["offset"] = offset
                self.resolve()

    def test_shared_sram_survives_only_until_handoff(self):
        table, images = self.resolve()
        ram = images["app"]["ram"]
        self.assertEqual((ram["origin"], ram["size"]), (0x20000000, 0x6FC00))
        self.assertEqual(images["bootloader"]["lifetime"], "boot")
        self.assertEqual(images["app"]["lifetime"], "application")
        for key in ("code", "ram"):
            live = images["bootloader"][key]
            self.assertLessEqual(live["origin"] + live["size"], ram["origin"] + ram["size"])
        self.assertEqual(table["partitions"]["psram_data"]["size"], 16 << 20)
        custom = Resolver().resolve(EXAMPLE / "product.yaml").plan
        self.assertEqual(custom["images"]["app"]["ram"], custom["images"]["bootloader"]["code"])

    def test_conflicts_in_the_same_stage_and_permanent_reservations(self):
        for name, offset, reason in [
            ("bootloader_ram_data", 0, "rom_scratch"),
            ("bootloader_ram_data", 0x20000, "bootloader.code"),
            ("hcpu_ram_data", 0x70000, "reserved.ipc"),
        ]:
            with self.subTest(name=name, offset=offset):
                self.source["partitions"] = self.source["partitions"][:2] + [
                    {
                        "name": name,
                        "type": "data",
                        "subtype": "ram",
                        "region": "hpsys_ram",
                        "offset": offset,
                        "size": 0x10000,
                    }
                ]
                with self.assertRaisesRegex(ConfigError, reason):
                    self.resolve()

    def test_physical_aliases_keep_concurrent_cores_exclusive(self):
        resources = Resources(self.board, None)
        spec = {"region": "hp_sram", "offset": 0x20000, "size": 0x10000}
        resources.reserve(spec, "loader", lifetime="boot")
        resources.reserve(spec, "hcpu", lifetime="application")
        with self.assertRaisesRegex(ConfigError, "lcpu.*hcpu"):
            resources.reserve(spec, "lcpu", lifetime="application")
        with self.assertRaisesRegex(ConfigError, "shared.*loader"):
            resources.reserve(spec, "shared")

    def test_bad_ptab_and_image_roles(self):
        for change, reason in [
            ({"version": 2}, "v3"),
            ({"chip": "SF32LB523UB6"}, "differs"),
            ({"partitions": self.source["partitions"] * 2}, "duplicate"),
        ]:
            with self.subTest(change=reason), self.assertRaisesRegex(ValueError, reason):
                resolve_ptab(PtabV3("board", {**self.source, **change}, silicon=self.db))
        self.product["images"]["app"]["core"] = "lcpu"
        with self.assertRaisesRegex(ConfigError, "incompatible"):
            self.resolve()

    def test_factory_image_is_bound_by_role(self):
        self.source["partitions"][1]["name"] = "factory_ui"
        table, images = self.resolve()
        self.assertEqual(table["bindings"]["app"], "factory_ui")
        self.assertEqual(images["app"]["code"]["origin"], 0x12020000)

    def test_product_cannot_inline_a_layout(self):
        self.product["images"]["app"]["slot"] = {"offset": 0, "size": 4096}
        with self.assertRaises(ConfigError):
            validate(self.product, SCHEMA, "mixed")
        del self.product["images"]["app"]["slot"]
        self.product["bundle_size"] = 0x20000
        with self.assertRaises(ConfigError):
            validate(self.product, SCHEMA, "mixed")
