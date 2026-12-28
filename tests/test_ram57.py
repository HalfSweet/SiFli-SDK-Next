"""Fault injection for the SF32LB57-LCD runner. These tests never open a serial port."""

import contextlib
import io
import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

from tools import ram57, serial57
from tools.config import ROOT, ConfigError, Resolver
from tools.serial57 import (
    AIRCR,
    CFGR,
    CFSR,
    CODE,
    CPACR,
    CPUID,
    CSR,
    DATA,
    DCRDR,
    DCRSR,
    DEMCR,
    DHCSR,
    DLL1CR,
    HFSR,
    HXT_CR1,
    IDR,
    STACK,
    VTOR,
    DebugLink,
    RamLayout,
)

ORIGINAL = 0x12020000
PAYLOAD = struct.pack("<II", STACK - 256, CODE + 9) + bytes(260)
LARGE_DATA, LARGE_STACK = 0x20050000, 0x2007F800
LARGE_PAYLOAD = struct.pack("<II", LARGE_STACK - 256, CODE + 9) + bytes(LARGE_DATA - CODE - 8)


class Target(DebugLink):
    """Model only the word registers and SRAM used by this handoff."""

    def __init__(self):
        super().__init__(Mock())
        self.uart.read_until.side_effect = [b"SF32LB57-LCD START\n", b"AW9523 ID=23\n", b"SF32LB57-LCD PASS\n"]
        self.words = {
            IDR: 0xC2051C01,
            CPUID: 0x410FD214,
            VTOR: ORIGINAL,
            DEMCR: 1 << 24,
            DHCSR: 0,
            CSR: 0x1001,
            CFGR: 0x24101,
            HFSR: 0,
            CFSR: 0,
            DATA: 0,
            DATA + 4: 12,
        }
        self.registers = {15: 0x108C, 16: 0x89000000}
        self.code_limit = DATA
        self.writes = []
        self.pages = {}
        self.corrupt = False
        self.launched = False
        self.active = True

    def _frame(self, command, response, size=0):
        if command in (b"ATSF32\x05!", b"ATSF32\x18!"):
            return
        addr, count = struct.unpack_from("<IH", command, 2)
        if command[:2] == b"@r":
            if addr in self.pages:
                return bytes(size) if self.corrupt else self.pages[addr]
            return struct.pack("<I", self.words[addr])
        self.writes.append(addr)
        if CODE <= addr < self.code_limit and addr + 4 * count <= self.code_limit:
            self.pages[addr] = command[8:]
            return
        if addr not in (DHCSR, DCRDR, DCRSR, DEMCR, AIRCR):
            raise AssertionError(f"unexpected register write at {addr:#x}")
        (value,) = struct.unpack("<I", command[8:])
        if addr == DHCSR:
            self.launched = value == 0xA05F0001
            if self.launched:
                self.words[VTOR] = CODE
            value = 0x10000 if self.launched else 0x30000
        elif addr == DCRSR:
            reg = value & 0xFFFF
            if value & 0x10000:
                self.registers[reg] = self.words[DCRDR] & (~1 if reg == 15 else -1)
            self.words[DCRDR] = self.registers[reg]
        self.words[addr] = value


class Ram57Test(unittest.TestCase):
    def setUp(self):
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))
        self.enterContext(patch.object(serial57.time, "sleep"))
        self.link = Target()

        def restart(original):
            self.assertEqual(original, ORIGINAL)
            self.assertFalse(self.link.words[DEMCR] & 1)
            self.link.words[DHCSR] = 0
            self.link.words[VTOR] = original

        self.restart = self.enterContext(patch.object(self.link, "_restart", side_effect=restart))

    def test_wrong_target_or_debugger_never_resets_or_writes(self):
        for address, value in [(IDR, 0), (CPUID, 1), (DEMCR, 1), (DHCSR, 1), (VTOR, CODE)]:
            with self.subTest(address=address), patch.dict(self.link.words, {address: value}):
                with self.assertRaises(ConfigError), self.link.ram_session():
                    self.fail("unexpected handoff")
                self.assertEqual(self.link.writes, [])
                self.restart.assert_not_called()

    def test_programming_checks_where_the_chip_boots_from(self):
        self.link.identify(any_package=True, nor=0x12000000)
        with self.assertRaisesRegex(ConfigError, "boots from NOR at 0x12000000"):
            self.link.identify(any_package=True, nor=0x14000000)
        with self.assertRaisesRegex(ConfigError, "expected SF32LB52, found SF32LB57"):
            self.link.identify(series="SF32LB52", any_package=True, nor=0x12000000)

    def test_handoff_and_fault_readback(self):
        with self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 5)
        self.restart.assert_called_once()
        self.assertEqual(b"".join(self.link.pages.values()), PAYLOAD)
        self.assertEqual(self.link.registers[13], STACK - 256)
        self.assertEqual(self.link.registers[15], CODE + 8)
        self.assertTrue(self.link.launched)
        self.link.uart.write.assert_called_once_with(b"Z")

    def test_large_image_loads_through_last_code_word_and_observes_large_ram(self):
        self.link.code_limit = LARGE_DATA
        self.link.words.update({LARGE_DATA: 0, LARGE_STACK - 4: 12})
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (folder / "firmware_app.elf").write_bytes(b"elf")
        product = ROOT / "examples/sf32lb57_lcd/product.yaml"
        plan = Resolver().resolve(product, mode="sram").plan
        image = plan["images"]["app"]
        self.assertEqual(RamLayout.select(image["code"], image["ram"]), RamLayout.LARGE)
        artifacts = (plan, {"app": LARGE_PAYLOAD}, {"images": {"app": {}}})
        symbols = Mock()
        symbols.get_symbol_by_name.side_effect = {
            "sf_exit_status": [{"st_size": 4, "st_value": LARGE_DATA}],
            "sf_verified_edges": [{"st_size": 4, "st_value": LARGE_STACK - 4}],
            "sf32lb57_lcd_runner_connect": [{}],
        }.get
        with (
            patch.object(ram57, "built_product", return_value=artifacts),
            patch.object(ram57, "load_image", return_value=(LARGE_PAYLOAD, {})),
            patch.object(ram57, "ELFFile") as elf,
            patch.object(ram57, "connect", return_value=contextlib.nullcontext(self.link)),
        ):
            elf.return_value.get_section_by_name.return_value = symbols
            ram57.run_ram(product, folder, "mock", 1, mode="sram")
        self.assertEqual(b"".join(self.link.pages.values()), LARGE_PAYLOAD)
        self.assertEqual(max(self.link.pages), LARGE_DATA - 256)
        self.assertEqual(self.link.registers[13], LARGE_STACK - 256)
        self.assertEqual(self.link.registers[15], CODE + 8)
        self.restart.assert_called_once()

    def test_runner_rejects_mixed_windows_or_vectors_before_connecting(self):
        product = ROOT / "examples/sf32lb57_lcd/product.yaml"
        plan = Resolver().resolve(product, mode="sram").plan
        image = plan["images"]["app"]
        large_vector = struct.pack("<I", LARGE_STACK - 256) + PAYLOAD[4:]
        with patch.object(ram57, "connect") as connect:
            for code_size, data, stack, payload in (
                (DATA - CODE, DATA, STACK, large_vector),
                (LARGE_DATA - CODE, LARGE_DATA, LARGE_STACK, PAYLOAD),
                (LARGE_DATA - CODE, LARGE_DATA, LARGE_STACK, LARGE_PAYLOAD + bytes(4)),
                (DATA - CODE, LARGE_DATA, LARGE_STACK, large_vector),
                (LARGE_DATA - CODE, DATA, STACK, PAYLOAD),
                (LARGE_DATA - CODE, LARGE_DATA, LARGE_STACK + 4, large_vector),
                (DATA - CODE, DATA, LARGE_STACK, large_vector),
            ):
                image["code"]["size"] = code_size
                image["ram"].update(origin=data, size=stack - data)
                artifacts = (plan, {"app": payload}, {})
                with (
                    self.subTest(code_size=code_size, data=data, stack=stack, size=len(payload)),
                    patch.object(ram57, "built_product", return_value=artifacts),
                    self.assertRaisesRegex(ConfigError, "layout|vectors|code window"),
                ):
                    ram57.run_ram(product, None, "unused", 1, mode="sram")
            connect.assert_not_called()

    def test_status_words_and_launch_are_bounded_by_the_selected_layout(self):
        for layout, other_base, other_stack in (
            (RamLayout.STANDARD, LARGE_DATA, LARGE_STACK),
            (RamLayout.LARGE, DATA, STACK),
        ):
            data, stack = layout.value
            for bad in (other_base, data - 4, data + 1, stack):
                symbols = Mock()
                symbols.get_symbol_by_name.return_value = [{"st_size": 4, "st_value": bad}]
                with self.assertRaisesRegex(ValueError, "sf_exit_status"):
                    ram57._status_addresses(symbols, layout)
            for payload in (
                struct.pack("<II", other_stack, CODE + 9) + bytes(4),
                struct.pack("<II", stack, data + 1) + bytes(4),
                struct.pack("<II", stack, CODE + 9) + bytes(data - CODE - 4),
            ):
                with self.assertRaises(ConfigError):
                    self.link.launch(payload, layout)
        with self.assertRaises(ConfigError):
            self.link.launch(PAYLOAD, (DATA, LARGE_STACK))
        self.assertEqual(self.link.writes, [])

    def test_corrupt_readback_and_interrupt_restart_without_launch(self):
        self.link.corrupt = True
        with self.assertRaisesRegex(ConfigError, "SRAM readback"), self.link.ram_session():
            self.link.launch(PAYLOAD)
        self.assertFalse(self.link.launched)
        self.assertEqual(list(self.link.pages), [CODE])
        self.restart.assert_called_once()
        with self.assertRaises(KeyboardInterrupt), self.link.ram_session():
            raise KeyboardInterrupt
        self.assertEqual(self.restart.call_count, 2)

    def test_entry_preconditions(self):
        for bad in (
            b"",
            PAYLOAD[:-1],
            PAYLOAD + bytes(DATA - CODE),
            bytes(12),
            struct.pack("<II", STACK, 0x12000001),
        ):
            with self.assertRaises(ConfigError):
                self.link.launch(bad)
        self.assertEqual(self.link.writes, [])
        self.link.words[CSR] = 0
        with self.assertRaisesRegex(ConfigError, "48 MHz"), self.link.ram_session():
            self.fail("unexpected handoff")
        self.assertFalse(self.link.pages)
        self.restart.assert_called_once()

    def test_blink_requires_expander_identification(self):
        self.link.uart.read_until.side_effect = [b"SF32LB57-LCD START\n", b"SF32LB57-LCD PASS\n"]
        with self.assertRaisesRegex(ConfigError, "expander"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 1)

    def test_application_without_output_counter(self):
        self.link.uart.read_until.side_effect = [b"SF32LB57-LCD START\n", b"SF32LB57-LCD PASS\n"]
        symbols = Mock()
        symbols.get_symbol_by_name.side_effect = {
            "sf_exit_status": [{"st_size": 4, "st_value": DATA}]
        }.get
        addresses = ram57._status_addresses(symbols)
        self.assertEqual(addresses, [DATA])
        with self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, addresses, 1)
        with self.assertRaisesRegex(ValueError, "sf_exit_status"):
            ram57._status_addresses(None)
        symbols.get_symbol_by_name.side_effect = [
            [{"st_size": 4, "st_value": DATA}],
            [{"st_size": 4, "st_value": CODE}],
        ]
        with self.assertRaisesRegex(ValueError, "sf_verified_edges"):
            ram57._status_addresses(symbols)

    def test_240mhz_requires_the_reference_buffer_lock_and_correct_dividers(self):
        # The ROM leaves the crystal buffer off. READY can still read as one.
        live = {CSR: 0x1003, CFGR: 0x26101, DLL1CR: 0x8203BA65, HXT_CR1: 0x1CA94A6F}
        self.link.words.update(live)
        self.link.words[CPACR] = 0
        with self.assertRaisesRegex(ConfigError, "CP10/CP11"):
            serial57.verify_dll1(self.link)
        self.link.words[CPACR] = 0xF00000
        serial57.verify_dll1(self.link)
        for addr, mask in [
            (CSR, 2),
            (CSR, 1 << 12),
            (CFGR, 1),
            (CFGR, 1 << 8),
            (CFGR, 1 << 12),
            (DLL1CR, 1 << 31),
            (DLL1CR, 1 << 13),
            (DLL1CR, 1 << 14),
            (DLL1CR, 1 << 2),
            (DLL1CR, 1),
            (HXT_CR1, 1 << 5),
        ]:
            with (
                self.subTest(addr=addr, mask=mask),
                patch.dict(self.link.words, {addr: live[addr] ^ mask}),
                self.assertRaisesRegex(ConfigError, "expected locked DLL1"),
            ):
                serial57.verify_dll1(self.link)

    def test_pass_text_cannot_hide_a_fault(self):
        self.link.words[CFSR] = 1
        with self.assertRaisesRegex(ConfigError, "CFSR=0x1"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 5)
        self.restart.assert_called_once()

    def test_mpu_failure_precedes_console(self):
        self.link.words[DATA] = 9
        with self.assertRaisesRegex(ConfigError, "MPU setup failed"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 0)
        self.restart.assert_called_once()

    def test_psram_failure_precedes_console(self):
        self.link.words[DATA] = 8
        with self.assertRaisesRegex(ConfigError, "PSRAM setup failed"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 0)
        self.restart.assert_called_once()

    def test_console_timeout_still_restarts(self):
        with self.assertRaisesRegex(ConfigError, "timed out"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 0)
        self.restart.assert_called_once()

    def test_port_disconnect_reports_original_error_and_recovery_instructions(self):
        self.restart.side_effect = OSError("USB disconnected")
        self.link.corrupt = True
        with (
            self.assertRaisesRegex(ConfigError, "SRAM readback.*USB disconnected.*RESET"),
            self.link.ram_session(),
        ):
            self.link.launch(PAYLOAD)
        self.restart.assert_called_once()
        self.assertFalse(self.link.active)

    def test_dpi_underrun_uses_the_application_status(self):
        self.link.uart.read_until.side_effect = [b"SF32LB57-LCD START\n", b"SF32LB57-LCD FAIL\n"]
        self.link.words[DATA] = 5
        with (
            self.assertRaisesRegex(ConfigError, "application failure.*status=5"),
            self.link.ram_session(),
        ):
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA], 1)

    def test_expander_failure_reports_reason(self):
        self.link.uart.read_until.side_effect = [b"SF32LB57-LCD START\n", b"SF32LB57-LCD FAIL\n"]
        self.link.words[DATA] = 4
        with self.assertRaisesRegex(ConfigError, "AW9523 probe failed"), self.link.ram_session():
            self.link.launch(PAYLOAD)
            ram57._observe(self.link, [DATA, DATA + 4], 1)
        self.restart.assert_called_once()

    def test_restart_checks_old_vector_and_releases_rts(self):
        target = Target()
        target._restart(ORIGINAL)
        self.assertFalse(target.uart.rts)
        self.assertTrue(target.active)
        target.words[VTOR] = CODE
        with (
            patch.object(serial57.time, "monotonic", side_effect=[0, 16]),
            self.assertRaisesRegex(ConfigError, "original boot vector"),
        ):
            target._restart(ORIGINAL)
        self.assertFalse(target.uart.rts)

    def test_uart_frames_reject_truncation_bad_channel_and_bad_ack(self):
        header = b"\x06\x00\x10\x00"
        answer = b"\xd2\x01\x1c\x05\xc2\x06"
        uart = Mock()
        uart.read_until.return_value = b"text~y"
        link = DebugLink(uart)
        uart.read.side_effect = [header, answer]
        self.assertEqual(link.read(IDR), 0xC2051C01)
        uart.write.assert_called_once_with(b"~y\x08\x00\x10\x00@r\x04\xb0\x00\x50\x01\x00")
        for h, body in [
            (header[:3], answer),
            (header[:2] + b"\x01\x00", answer),
            (header, answer[:-1]),
            (header, answer[:-1] + b"\x00"),
        ]:
            uart.read.side_effect = [h, body]
            with self.assertRaises(ConfigError):
                link.read(IDR)
        uart.read_until.return_value = b""
        with self.assertRaisesRegex(ConfigError, "timeout"):
            link.read(IDR)

    def test_bad_or_stale_artifacts_rejected_before_serial_open(self):
        product = ROOT / "examples/sf32lb57_lcd/product.yaml"
        plan = Resolver().resolve(product, mode="sram").plan
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        raw = json.dumps(plan).encode()
        (folder / "firmware.plan.json").write_bytes(raw)
        (folder / "firmware.bin").write_bytes(b"truncated")
        (folder / "firmware.manifest.json").write_text("{}")
        with patch.object(ram57, "connect") as connect:
            with self.assertRaisesRegex(ConfigError, "invalid firmware bundle"):
                ram57.run_ram(product, folder, "unused", 1, mode="sram")
            with patch.object(
                ram57, "built_product", return_value=(plan, {"app": LARGE_PAYLOAD}, {})
            ):
                (folder / "firmware_app.elf").write_bytes(b"not an ELF")
                with self.assertRaisesRegex(ConfigError, "invalid SF32LB57 ELF"):
                    ram57.run_ram(product, folder, "unused", 1, mode="sram")
            with (
                patch.object(ram57, "built_product", return_value=({"soc": "mps2_an505"}, {}, {})),
                self.assertRaisesRegex(ConfigError, "requires an SF32LB57 product"),
            ):
                ram57.run_ram(product, folder, "unused", 1, mode="sram")
            connect.assert_not_called()
