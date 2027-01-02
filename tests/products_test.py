"""Tests against the actual artifacts, including malformed-image counterexamples."""

import itertools
import json
import os
import struct
import sys
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles

from tools.pack import digest, load_image, pack, unpack

FILES = runfiles.Create()


def artifact(product, suffix, *, group="examples"):
    key = f"{os.environ['TEST_WORKSPACE']}/{group}/{product}/firmware{suffix}"
    return Path(FILES.Rlocation(key))


def plan_and_files(product, *, group="examples"):
    plan = json.loads(artifact(product, ".plan.json", group=group).read_bytes())
    files = {name: artifact(product, f"_{name}.elf", group=group) for name in plan["images"]}
    return plan, files


class ProductsTest(unittest.TestCase):
    def test_bazel_python_matches_the_sdk(self):
        pin = Path(FILES.Rlocation(f"{os.environ['TEST_WORKSPACE']}/.python-version"))
        self.assertEqual(
            f"{sys.version_info.major}.{sys.version_info.minor}", pin.read_text().strip()
        )

    def test_round_trip_and_padding(self):
        for product in (
            "dual",
            "freertos",
            "bare",
            "cpp",
            "nano",
            "nano_analog",
            "nano_extdma",
            "nano_i2c_async",
            "nano_identity",
            "nano_sht30",
            "nano_timekeeping",
            "rtx",
            "direct",
            "pinmux52",
            "minimal",
            "mosaico_lvgl",
            "sf32lb57_lcd",
            "sf32lb57_lcd_audio",
            "sf32lb57_lcd_coremark",
            "sf32lb57_lcd_dma",
            "sf32lb57_lcd_lvgl",
            "sf32lb57_lcd_lvgl_dpi",
            "sf32lb57_lcd_psram",
            "sf32lb57_lcd_rgb",
            "sf32lb57_lcd_sdcard",
            "sf32lb58_core_coremark",
        ):
            with self.subTest(product=product):
                boots_from_nor = product.startswith(("sf32lb57_lcd", "mosaico"))
                group = "tests/sram" if boots_from_nor else "examples"
                plan, files = plan_and_files(product, group=group)
                self.assertEqual(plan["mode"], "sram")
                data = artifact(product, ".plan.json", group=group).read_bytes()
                bundle = artifact(product, ".bin", group=group).read_bytes()
                manifest = json.loads(artifact(product, ".manifest.json", group=group).read_bytes())
                decoded, images = unpack(data, manifest, bundle)
                self.assertEqual(decoded, plan)
                self.assertEqual(manifest["part"], plan["part"])
                self.assertEqual(digest(data), manifest.pop("plan_sha256"))
                self.assertEqual(len(bundle), plan["bundle_size"])
                self.assertEqual((bundle, manifest), pack(plan, dict(reversed(files.items()))))
                self.assertEqual(manifest["sha256"], digest(bundle))
                for name, image in plan["images"].items():
                    info = manifest["images"][name]
                    start = image["slot"]["offset"]
                    size = image["slot"]["size"]
                    used = info["used"]
                    self.assertEqual(images[name], bundle[start : start + used])
                    self.assertEqual(info["offset"], start)
                    self.assertEqual(info["elf_sha256"], digest(files[name].read_bytes()))
                    self.assertEqual(info["sha256"], digest(bundle[start : start + used]))
                    self.assertEqual(bundle[start + used : start + size], b"\xff" * (size - used))
                    with files[name].open("rb") as f:
                        elf = ELFFile(f)
                        hard = image["core"] != "lcpu"
                        self.assertEqual(image["abi"], "aapcs_vfp" if hard else "aapcs_soft")
                        self.assertEqual(elf["e_flags"] & 0x600, 0x400 if hard else 0x200)
                        self.check_picolibc(elf)
                        self.check_debug_info(elf)
                        for seg in elf.iter_segments("PT_LOAD"):
                            offset = start + seg["p_paddr"] - image["code"]["origin"]
                            self.assertEqual(bundle[offset : offset + seg["p_filesz"]], seg.data())

    def check_debug_info(self, elf):
        # The prebuilt C library has its own units, so look for one compiled by the SDK.
        names = (
            unit.get_top_DIE().attributes["DW_AT_name"].value
            for unit in elf.get_dwarf_info().iter_CUs()
        )
        self.assertTrue(any(name.startswith(b"components/") for name in names))

    def test_default_xip(self):
        for product in (
            "sf32lb57_lcd",
            "sf32lb57_lcd_async",
            "sf32lb57_lcd_audio",
            "sf32lb57_lcd_coremark",
            "sf32lb57_lcd_dma",
            "sf32lb57_lcd_drivers",
            "ezip",
            "sf32lb57_lcd_flash",
            "sf32lb57_lcd_libc",
            "sf32lb57_lcd_lvgl",
            "sf32lb57_lcd_lvgl_dpi",
            "sf32lb57_lcd_memory",
            "sf32lb57_lcd_psram",
            "sf32lb57_lcd_ptm",
            "sf32lb57_lcd_rgb",
            "sf32lb57_lcd_sdcard",
            "sf32lb57_lcd_sht30",
            "sf32lb57_lcd_spi",
            "mosaico_lvgl",
        ):
            with self.subTest(product=product):
                plan, files = plan_and_files(product)
                self.assertEqual(plan["mode"], "xip")
                self.assertEqual(set(files), {"app", "bootloader"})
                self.assertNotIn("bundle_size", plan)
                self.assertTrue(plan["images"]["app"]["xip"])
                base = 0x14000000 if product == "mosaico_lvgl" else 0x12000000
                self.assertEqual(plan["images"]["app"]["code"]["origin"], base + 0x20000)
                folder = files["app"].parent
                manifest = json.loads((folder / "flash.json").read_bytes())
                self.assertEqual(manifest["part"], plan["part"].upper())
                addresses = {
                    "ftab.bin": base,
                    "bootloader.bin": base + 0x10000,
                    "app.bin": base + 0x20000,
                }
                self.assertEqual(manifest["files"].keys(), addresses.keys())
                for binary, address in addresses.items():
                    raw = (folder / binary).read_bytes()
                    self.assertEqual(
                        manifest["files"][binary],
                        {"address": address, "length": len(raw), "sha256": digest(raw)},
                    )
                for name, path in files.items():
                    payload, _ = load_image(name, plan["images"][name], path.read_bytes())
                    self.assertEqual((folder / f"{name}.bin").read_bytes(), payload)
                with files["app"].open("rb") as stream:
                    self.check_picolibc(ELFFile(stream))

    def check_picolibc(self, elf):
        """Every core uses native Arm TLS, including soft-float LCPU images."""
        symbols = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
        forbidden = {"_impure_ptr", "_global_impure_ptr", "__getreent", "_reclaim_reent", "__errno"}
        self.assertFalse(forbidden.intersection(symbols))
        self.assertFalse({s for s in symbols if s.startswith("__emutls")})
        self.assertTrue({"_init_tls", "_set_tls"} <= symbols.keys())

        (tls,) = elf.iter_segments("PT_TLS")
        addr = {name: sym["st_value"] for name, sym in symbols.items()}
        self.assertEqual(addr["__tls_base"], tls["p_vaddr"])
        self.assertEqual(addr["__tls_size"], tls["p_memsz"])
        self.assertEqual(addr["__tls_align"], tls["p_align"])
        self.assertEqual(addr["__tdata_size"], tls["p_filesz"])
        self.assertEqual(addr["__arm32_tls_tcb_offset"], max(8, tls["p_align"]))
        self.assertGreaterEqual(addr["__tls"], tls["p_vaddr"] + tls["p_memsz"])

        # STT_TLS values are offsets within the module's TLS block.
        errno = symbols["errno"]
        self.assertEqual(errno["st_info"]["type"], "STT_TLS")
        self.assertEqual(errno["st_size"], 4)
        self.assertEqual(errno["st_shndx"], elf.get_section_index(".tbss"))
        self.assertGreaterEqual(addr["errno"], addr["__tbss_offset"])
        self.assertLessEqual(addr["errno"] + 4, tls["p_memsz"])
        if "__sf_errno_tpoff" in addr:
            self.assertEqual(
                addr["__sf_errno_tpoff"], addr["errno"] + addr["__arm32_tls_tcb_offset"]
            )

    def check_main_stack(self, image, addr):
        """An automatic heap fills the RAM up to the main stack. Otherwise the stack gets it."""
        stack = addr["__StackTop"] - addr["__StackLimit"]
        heap = addr["__StackLimit"] - addr["__sf_heap_start"]
        self.assertEqual(addr["__sf_heap_size"], heap)
        if image["auto_heap"]:
            self.assertEqual(stack, image["main_stack"])
            self.assertGreaterEqual(heap, 4096)
        else:
            self.assertGreaterEqual(stack, image["main_stack"])
            self.assertEqual(heap, 0)

    def test_heap_reservation_and_libc(self):
        for product in ("sf32lb57_lcd_memory", "sf32lb57_lcd_psram", "sf32lb57_lcd_dma"):
            plan, files = plan_and_files(product)
            app = plan["images"]["app"]
            with self.subTest(product=product), files["app"].open("rb") as f:
                elf = ELFFile(f)
                addr = {
                    s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
                }
                self.assertFalse({"sbrk", "_sbrk", "__malloc_free_list"}.intersection(addr))
                heap = elf.get_section_by_name(".heap")
                self.check_main_stack(app, addr)
                if product == "sf32lb57_lcd_dma":  # Only the default heap, and no caller of malloc.
                    self.assertFalse(heap and heap["sh_size"])
                    self.assertIn("sf_heap_regions", addr)
                    self.assertNotIn("malloc", addr)
                    continue
                expected = {"sf_heap_regions", "tlsf_memalign", "malloc", "realloc", "free"}
                if product == "sf32lb57_lcd_memory":
                    expected.add("reallocf")
                self.assertFalse(expected - addr.keys())
                size = sum(
                    r["placement"]["size"]
                    for r in app["instances"]["memory"].values()
                    if r["config"]["region"] == "sram"
                )
                self.assertEqual(heap["sh_type"], "SHT_NOBITS")
                self.assertEqual(heap["sh_size"], size)
                self.assertEqual(heap["sh_addr"] % 8, 0)
                self.assertGreaterEqual(heap["sh_addr"], app["ram"]["origin"])
                zero, words = struct.unpack("<II", elf.get_section_by_name(".zero.table").data())
                self.assertGreaterEqual(heap["sh_addr"], zero + 4 * words)
                self.assertEqual(addr["__sf_heap_start"], heap["sh_addr"] + size)

    def test_psram_dma_map(self):
        for group in ("examples", "tests/sram"):
            with self.subTest(group=group):
                self.check_psram_dma_map(group)

    def check_psram_dma_map(self, group):
        plan, files = plan_and_files("sf32lb57_lcd_psram", group=group)
        app = plan["images"]["app"]
        bank = plan["silicon"]["memory"]["mpi1"]
        dma_size = app["instances"]["memory"]["display"]["placement"]["size"]
        with files["app"].open("rb") as f:
            elf = ELFFile(f)
            syms = {sym.name: sym for sym in elf.get_section_by_name(".symtab").iter_symbols()}
            spans = syms["sf_mem_dma_spans"]
            section = elf.get_section(spans["st_shndx"])
            offset = spans["st_value"] - section["sh_addr"]
            # RAM, the read-only code region and external PSRAM.
            self.assertEqual(len(app["dma_grants"]), 3)
            code, external, end = struct.iter_unpack(
                "<6I", section.data()[offset + 24 : offset + 4 * 24]
            )
            alias = 0 if group == "tests/sram" else 0x50000000
            masters = 1 << 0 | 1 << 1 | 1 << 4  # GPDMA1, LCDC and EZIP
            self.assertEqual(
                code, (app["code"]["origin"], app["code"]["size"], 0, 0, masters, alias)
            )
            self.assertEqual(
                external,
                (
                    bank["sbus"] + bank["size"] - dma_size,
                    dma_size,
                    1,
                    syms["sf_external_ready"]["st_value"],
                    1,
                    0,
                ),
            )
            self.assertEqual(end, (0,) * 6)
            for seg in elf.iter_segments("PT_LOAD"):
                self.assertLess(seg["p_vaddr"] + seg["p_memsz"], bank["sbus"])

    def test_sf32lb57_lcd_libc_template(self):
        plan, files = plan_and_files("sf32lb57_lcd_libc")
        image = plan["images"]["app"]
        with files["app"].open("rb") as f:
            elf = ELFFile(f)
            addr = {
                s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
            }
            self.assertTrue(
                {"strtol", "snprintf", "errno", "rand", "__aeabi_read_tp"} <= addr.keys()
            )
            # rand's nonzero seed must be available to initialize every task,
            # even after another task has modified its private copy.
            template = elf.get_section_by_name(".tdata").data()
            self.assertTrue(any(template))
            self.assertEqual(len(template), addr["__tdata_size"])
            offset = addr["__tdata_source"] - image["code"]["origin"]
            bundle = (files["app"].parent / "app.bin").read_bytes()
            self.assertEqual(bundle[offset : offset + len(template)], template)

    def test_sf32lb57_lcd_displays_select_their_lvgl_config_and_transport(self):
        for dpi, group in itertools.product((False, True), ("examples", "tests/sram")):
            product = "sf32lb57_lcd_lvgl_dpi" if dpi else "sf32lb57_lcd_lvgl"
            with self.subTest(product=product, group=group):
                plan, files = plan_and_files(product, group=group)
                image = plan["images"]["app"]
                stack = 0x2007F800 if group == "tests/sram" else 0x2006FC00
                self.assertEqual(image["ram"]["origin"] + image["ram"]["size"], stack)
                external = [g for g in image["dma_grants"] if g["external"]]
                self.assertEqual(len(external), int(dpi))
                if dpi:
                    self.assertEqual(external[0]["masters"], ["lcdc"])
                    self.assertGreater(external[0]["size"], 2 * 1024 * 600 * 2)
                with files["app"].open("rb") as stream:
                    symbols = {
                        s.name: s["st_size"]
                        for s in ELFFile(stream).get_section_by_name(".symtab").iter_symbols()
                    }
                # GCC suffixes this local array with .0 and Clang prefixes it with lv_mem_init.
                pools = [
                    size for name, size in symbols.items() if "work_mem_int" in name.split(".")
                ]
                self.assertEqual(pools, [(48 if dpi else 64) * 1024])
                self.assertIn("lv_init", symbols)
                self.assertIn("sf_lvgl_display_open", symbols)
                self.assertIn("sf_lvgl_display_wait", symbols)
                self.assertEqual("sf32lb57_lcd_dpi_open" in symbols, dpi)
                self.assertEqual("sf_lcdc_dpi_display" in symbols, dpi)
                self.assertEqual("sf_co5300_open" in symbols, not dpi)
                self.assertEqual("sf_co5300_display" in symbols, not dpi)
                self.assertEqual("sf_psram_ready" in symbols, dpi)

    def test_sf32lb57_lcd_dma_vectors(self):
        for product in ("sf32lb57_lcd_dma", "sf32lb57_lcd_async"):
            _, files = plan_and_files(product)
            with self.subTest(product=product), files["app"].open("rb") as f:
                elf = ELFFile(f)
                symbols = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
                vectors = struct.unpack_from("<256I", elf.get_section_by_name(".text").data())
                default = symbols["Default_Handler"]["st_value"]
                claimed = {50: "DMAC1_CH1", 54: "DMAC1_CH5"}
                if product == "sf32lb57_lcd_async":
                    claimed.update({59: "USART1", 60: "SPI1", 74: "USART2", 95: "USART3"})
                for irq in (*range(50, 58), 59, 60, 74, 95):
                    if irq in claimed:
                        handler = symbols[f"{claimed[irq]}_IRQHandler"]
                        self.assertEqual(handler["st_info"]["bind"], "STB_GLOBAL")
                        self.assertEqual(vectors[16 + irq], handler["st_value"])
                        self.assertNotEqual(vectors[16 + irq], default)
                    else:
                        self.assertEqual(vectors[16 + irq], default)

    def test_cmsis_startup(self):
        for product in ("dual", "bare", "freertos", "rtx", "nano", "direct", "sf32lb57_lcd"):
            plan, files = plan_and_files(product)
            for name, image in plan["images"].items():
                with self.subTest(product=product, core=image["core"]), files[name].open("rb") as f:
                    elf = ELFFile(f)
                    syms = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
                    addr = {name: sym["st_value"] for name, sym in syms.items()}
                    base = image["code"]["origin"]
                    self.assertEqual(
                        (addr["__Vectors"], syms["__Vectors"]["st_size"]), (base, 1024)
                    )
                    self.assertEqual(base % 1024, 0)
                    vectors = struct.unpack_from("<256I", elf.get_section_by_name(".text").data())
                    self.assertEqual(addr["__StackTop"], image["retained"]["origin"])
                    self.assertEqual(vectors[:2], (addr["__StackTop"], base + 0x401))
                    self.assertEqual(vectors[1], addr["Reset_Handler"])
                    self.assertEqual(addr["_start"], addr["sf_entry"])
                    self.assertEqual([i for i, v in enumerate(vectors) if not v], [8, 9, 10, 13])
                    self.assertTrue(all(v & 1 for v in vectors[1:] if v))
                    uses_kernel = image["runtime"] != "baremetal"
                    for slot, handler in (
                        (11, "SVC_Handler"),
                        (14, "PendSV_Handler"),
                        (15, "SysTick_Handler"),
                    ):
                        self.assertEqual(vectors[slot], addr[handler])
                        self.assertEqual(vectors[slot] != addr["Default_Handler"], uses_kernel)
                    self.assertEqual(vectors[3], addr["HardFault_Handler"])
                    self.assertEqual(syms["HardFault_Handler"]["st_info"]["bind"], "STB_WEAK")
                    handlers = {addr["Default_Handler"]}
                    if uses_kernel and "sf_i2c_open" in addr:  # Blocking I2C sleeps on its IRQ.
                        handlers |= {addr[f"I2C{n}_IRQHandler"] for n in range(1, 5)}
                        self.assertEqual(len(handlers), 5)
                    self.assertEqual(set(vectors[16:]), handlers)
                    if image["core"] == "lcpu":
                        self.assertIn("HCPU2LCPU_IRQHandler", addr)
                        self.assertNotIn("LCPU2HCPU_IRQHandler", addr)
                    if image["core"] == "hcpu":
                        self.assertIn("LCPU2HCPU_IRQHandler", addr)
                        self.assertNotIn("HCPU2LCPU_IRQHandler", addr)
                        self.assertEqual("CAN2_IRQHandler" in addr, plan["soc"] == "sf32lb57x")
                        self.assertEqual("EXTDMA_IRQHandler" in addr, plan["soc"] == "sf32lb52x")

                    data, bss = (elf.get_section_by_name(s) for s in (".data", ".bss"))
                    copy = struct.unpack("<III", elf.get_section_by_name(".copy.table").data())
                    zero = struct.unpack("<II", elf.get_section_by_name(".zero.table").data())
                    self.assertEqual(copy[1:], (data["sh_addr"], data["sh_size"] // 4))
                    self.assertEqual(zero, (bss["sh_addr"], bss["sh_size"] // 4))
                    self.assertEqual(addr["__sf_heap_start"], bss["sh_addr"] + bss["sh_size"])
                    self.check_main_stack(image, addr)
                    if copy[2]:
                        self.assertEqual(
                            copy[0],
                            next(
                                seg["p_paddr"]
                                for seg in elf.iter_segments("PT_LOAD")
                                if seg["p_vaddr"] == data["sh_addr"]
                            ),
                        )

    def test_unpack_rejects_partial_or_corrupt_products(self):
        plan = artifact("dual", ".plan.json").read_bytes()
        manifest = json.loads(artifact("dual", ".manifest.json").read_bytes())
        bundle = artifact("dual", ".bin").read_bytes()
        with self.assertRaisesRegex(ValueError, "product bundle"):
            unpack(plan, manifest, bundle[:-1])
        with self.assertRaisesRegex(ValueError, "product bundle"):
            unpack(plan + b" ", manifest, bundle)
        with self.assertRaisesRegex(ValueError, "planned product"):
            unpack(plan, {**manifest, "part": "sf32lb52jud6"}, bundle)
        lcpu = manifest["images"].pop("lcpu")
        with self.assertRaisesRegex(ValueError, "planned product"):
            unpack(plan, manifest, bundle)
        for field, value in [("offset", 0), ("used", 0x1801), ("entry", 0), ("sha256", "bad")]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "lcpu"):
                manifest["images"]["lcpu"] = {**lcpu, field: value}
                unpack(plan, manifest, bundle)

    def test_direct_image_only_links_silicon(self):
        with artifact("direct", "_app.elf").open("rb") as stream:
            elf = ELFFile(stream)
            symbols = {s.name for s in elf.get_section_by_name(".symtab").iter_symbols()}
        self.assertTrue(
            {"Reset_Handler", "SystemInit", "sf_entry", "sf_poll_delay_ms", "sf_gpio_configure"}
            <= symbols
        )
        forbidden = (
            "sf_app_",
            "sf_board_",
            "sf_runtime_",
            "sf_output_",
            "sf_pulse_",
            "sf_sleep_",
            "xTask",
            "osKernel",
            "osRtx",
            "malloc",
        )
        self.assertFalse({s for s in symbols if s.startswith(forbidden)})

    def test_linked_controllers_need_an_owner(self):
        plan, files = plan_and_files("sf32lb57_lcd_spi")
        image = plan["images"]["app"]
        self.assertNotIn("sf_uart_hw1", image["forbidden_symbols"])
        image["forbidden_symbols"]["sf_uart_hw1"] = "USART1 belongs to another image"
        with self.assertRaisesRegex(ValueError, "app: links sf_uart_hw1, but USART1"):
            load_image("app", image, files["app"].read_bytes())

    def test_standard_entry_only_links_selected_bsp_libraries(self):
        # Products can select different C libraries with the exact same hardware plan.
        rgb_plan, _ = plan_and_files("sf32lb57_lcd_rgb")
        sensor_plan, _ = plan_and_files("sf32lb57_lcd_sht30")
        self.assertEqual(rgb_plan, sensor_plan)
        for product in (
            "minimal",
            "sf32lb57_lcd_spi",
            "sf32lb57_lcd_async",
            "sf32lb57_lcd_dma",
            "sf32lb57_lcd_rgb",
            "sf32lb57_lcd_sht30",
            "sf32lb57_lcd",
        ):
            plan, files = plan_and_files(product)
            with self.subTest(product=product), files["app"].open("rb") as stream:
                table = ELFFile(stream).get_section_by_name(".symtab")
                symbols = {s.name for s in table.iter_symbols()}
                self.assertTrue({"sf_app_main", "sf_exit_status", "sf_runtime_start"} <= symbols)
                self.assertEqual(plan["board"], None if product == "minimal" else "sf32lb57-lcd")
                self.assertEqual(plan["part"], "sf32lb57gyd7n6")
                serial = product not in ("minimal", "sf32lb57_lcd_rgb")
                self.assertEqual("sf32lb57_lcd_console_open" in symbols, serial)
                self.assertEqual("sf_uart1" in symbols, serial)
                self.assertEqual("sf_uart_hw1" in symbols, serial)
                unused = {"sf_uart2", "sf_uart3", "sf_uart_hw2", "sf_uart_hw3"}
                self.assertTrue(unused.isdisjoint(symbols))
                self.assertEqual("sf32lb57_lcd_runner_connect" in symbols, serial)
                self.assertEqual(
                    "sf32lb57_lcd_i2c_open" in symbols, product in ("sf32lb57_lcd_rgb", "sf32lb57_lcd_sht30", "sf32lb57_lcd")
                )
                self.assertEqual("sht30_measure" in symbols, product == "sf32lb57_lcd_sht30")
                self.assertEqual("sf_aw9523_probe" in symbols, product in ("sf32lb57_lcd_rgb", "sf32lb57_lcd"))
                if product == "minimal":
                    self.assertFalse(
                        any(s.startswith(("sf_uart", "sf_i2c", "sf32lb57_lcd")) for s in symbols)
                    )

    def test_peripheral_link_isolation(self):
        features = {
            "nano_analog": {"sf_gpadc_open", "sf_tsen_read"},
            "nano_extdma": {"sf_extdma_open"},
            "nano_i2c_async": {"sf_i2c_write_async", "sf_i2c_read_async", "sf_i2c_cancel"},
            "nano_identity": {"sf_efuse_read_uid", "sf_rng_fill"},
            "nano_sht30": {"sht30_measure"},
            "nano_timekeeping": {"sf_rtc_read", "sf_btim_open", "sf_lptim_open"},
            "sf32lb57_lcd_audio": {"sf32lb57_lcd_pdm_open", "sf_pdm_read", "sf_aw9523_probe"},
            "sf32lb57_lcd_sdcard": {"sf32lb57_lcd_sdcard_open", "sf_sdcard_read"},
        }
        optional = set.union(*features.values()) | {"sf_sdcard_write", "sf32lb57_lcd_qspi_open"}
        for product, expected in features.items():
            with self.subTest(product=product), artifact(product, "_app.elf").open("rb") as f:
                table = ELFFile(f).get_section_by_name(".symtab")
                self.assertEqual(optional & {s.name for s in table.iter_symbols()}, expected)

    def test_sht30_links_only_requested_controller(self):
        for board, bus in (("nano", "sf_nano_i2c_open"), ("sf32lb57_lcd", "sf32lb57_lcd_i2c_open")):
            with self.subTest(board=board), artifact(f"{board}_sht30", "_app.elf").open("rb") as f:
                symbols = {s.name for s in ELFFile(f).get_section_by_name(".symtab").iter_symbols()}
                self.assertTrue({bus, "sht30_measure", "sf_i2c_open"} <= symbols)
                for prefix in ("sf_i2c", "sf_i2c_hw"):
                    controllers = {f"{prefix}{i}" for i in range(1, 5)}
                    self.assertEqual(symbols & controllers, {f"{prefix}1"})
                self.assertFalse({"sf_gpio_configure", "sf_aw9523_probe"} & symbols)

    def test_runtime_and_driver_isolation(self):
        runtimes = {
            "freertos": {"xTaskCreateStatic", "vTaskDelay", "vTaskStartScheduler"},
            "rtx5": {"osThreadNew", "osDelay", "osKernelStart", "osRtxTick_Handler"},
            "baremetal": {"sf_poll_delay_ms"},
        }
        for product, name, runtime, trace, gpio in [
            ("freertos", "app", "freertos", True, False),
            ("dual", "hcpu", "freertos", True, False),
            ("bare", "app", "baremetal", True, False),
            ("nano", "app", "baremetal", False, True),
            ("sf32lb57_lcd", "app", "freertos", True, False),
            ("rtx", "app", "rtx5", True, False),
        ]:
            with self.subTest(product=product, image=name):
                with artifact(product, f"_{name}.elf").open("rb") as stream:
                    elf = ELFFile(stream)
                    self.assertEqual(elf["e_machine"], "EM_ARM")
                    symbols = {s.name for s in elf.get_section_by_name(".symtab").iter_symbols()}
                self.assertTrue({"sf_app_main", "sf_pulse_run", "sf_entry"} <= symbols)
                self.assertEqual(symbols & set.union(*runtimes.values()), runtimes[runtime])
                self.assertEqual("sf_trace_edge" in symbols, trace)
                self.assertEqual("sf_gpio_configure" in symbols, gpio)
                self.assertEqual("sf_aw9523_probe" in symbols, product in ("dual", "sf32lb57_lcd"))
                self.assertTrue({"malloc", "pvPortMalloc", "rt_thread_create"}.isdisjoint(symbols))

    def test_sf32lb57_lcd_ram_handoff(self):
        plan, files = plan_and_files("sf32lb57_lcd", group="tests/sram")
        app = plan["images"]["app"]
        self.assertEqual((plan["soc"], app["clock_hz"]), ("sf32lb57x", 48_000_000))
        self.assertEqual((app["code"]["origin"], app["ram"]["origin"]), (0x20010000, 0x20050000))
        payload, info = load_image("app", app, files["app"].read_bytes())
        self.assertEqual(len(payload) % 4, 0)
        self.assertEqual(int.from_bytes(payload[:4], "little"), 0x2007F700)
        self.assertEqual(info["entry"], 0x20010401)
        with files["app"].open("rb") as stream:
            table = ELFFile(stream).get_section_by_name(".symtab")
            for name in ("sf_exit_status", "sf_verified_edges"):
                (obj,) = table.get_symbol_by_name(name)
                self.assertEqual(obj["st_size"], 4)
                self.assertTrue(0x20050000 <= obj["st_value"] <= 0x2007F7FC)
            for name in (
                "sf_i2c_read_reg8",
                "sf_i2c_hw_transfer",
                "sf_i2c_write_reg8",
                "sf_uart_write_string",
                "sf_uart_hw_write_string",
                "sf_aw9523_restore",
            ):
                self.assertIsNotNone(table.get_symbol_by_name(name))

    def test_sf32lb58_core_coremark(self):
        plan, files = plan_and_files("sf32lb58_core_coremark")
        app = plan["images"]["app"]
        self.assertEqual(
            (plan["soc"], plan["board"], plan["part"], plan["mode"]),
            ("sf32lb58x", "sf32lb58-core", "sf32lb586vdd36", "sram"),
        )
        self.assertEqual((app["code"]["origin"], app["ram"]["origin"]), (0x00010000, 0x20010000))
        self.assertEqual(app["clock_hz"], 48_000_000)
        with files["app"].open("rb") as f:
            elf = ELFFile(f)
            syms = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
            self.assertIn("sf58_psram_prepare", syms)
            self.assertIn("sf58_psram_start", syms)
            self.assertIn("sf_coremark_run", syms)
            self.assertIn("LCPU2HCPU_IRQHandler", syms)
            self.assertIn("CAN2_IRQHandler", syms)
            self.assertIn("EXTDMA_IRQHandler", syms)
            self.assertNotIn("HCPU2LCPU_IRQHandler", syms)
            self.assertEqual(
                {k: v["config"]["controller"] for k, v in app["instances"]["psram"].items()},
                {"primary": "mpi1", "secondary": "mpi2"},
            )

    def test_reject_swapped_images_and_missing_inputs(self):
        plan, files = plan_and_files("dual")
        with self.assertRaisesRegex(ValueError, "exactly one ELF"):
            pack(plan, {"hcpu": files["hcpu"]})
        with self.assertRaisesRegex(ValueError, "incompatible ABI"):
            pack(plan, {"hcpu": files["lcpu"], "lcpu": files["hcpu"]})

    def test_reject_slot_overlap_and_overflow(self):
        plan, files = plan_and_files("dual")
        plan["images"]["lcpu"]["slot"]["offset"] -= 4
        with self.assertRaisesRegex(ValueError, "overlaps"):
            pack(plan, files)
        plan["images"]["hcpu"]["slot"]["size"] = 64
        with self.assertRaisesRegex(ValueError, "exceeds partition"):
            pack(plan, files)

    def test_reject_bss_overflow(self):
        plan, files = plan_and_files("dual")
        image = plan["images"]["hcpu"]
        image["ram"]["size"] = 128
        with self.assertRaisesRegex(ValueError, "runtime span outside RAM"):
            load_image("hcpu", image, files["hcpu"].read_bytes())

    def test_reject_vector_and_abi_corruption(self):
        plan, files = plan_and_files("bare")
        image = plan["images"]["app"]
        with files["app"].open("rb") as stream:
            first = next(ELFFile(stream).iter_segments("PT_LOAD"))
        raw = bytearray(files["app"].read_bytes())
        raw[18:20] = (3).to_bytes(2, "little")  # ELF32 e_machine, EM_386.
        with self.assertRaisesRegex(ValueError, "expected EM_ARM"):
            load_image("app", image, raw)
        raw = bytearray(files["app"].read_bytes())
        raw[first["p_offset"] + 4] ^= 1
        with self.assertRaisesRegex(ValueError, "reset vector"):
            load_image("app", image, raw)
        raw = bytearray(files["app"].read_bytes())
        raw[37] ^= 6  # Swap the ARM hard and soft float flags in e_flags.
        with self.assertRaisesRegex(ValueError, "ABI"):
            load_image("app", image, raw)


if __name__ == "__main__":
    unittest.main()
