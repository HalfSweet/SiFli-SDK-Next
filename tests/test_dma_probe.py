"""Exercise the UART DMA probe through the SF32LB57-LCD SRAM runner without a serial port."""

import io
import unittest
from contextlib import nullcontext, redirect_stdout
from unittest.mock import Mock, call, patch

from tools import ram57
from tools.config import ConfigError
from tools.serial57 import CFSR, CODE, DATA, HFSR, VTOR, RamLayout

TX = b"UART TX IRQ OK\n"
RX = b"UART RX READY\n"
RING_RX = b"UART RING READY\r\n"
RING_TX = [f"UART RING TX {n:02}\n".encode() for n in range(1, 5)]
PASS = b"SF32LB57-LCD PASS\n"
START = [b"SF32LB57-LCD START\n"]


class DmaProbeTest(unittest.TestCase):
    def setUp(self):
        self.enterContext(redirect_stdout(io.StringIO()))
        self.image = {
            "components": {"dma_probe": {}},
            "instances": {},
            "clock_hz": 48_000_000,
        }
        link = Mock()
        link.ram_session.return_value = nullcontext()
        link.read.side_effect = {VTOR: CODE, CFSR: 0, HFSR: 0, DATA: 0}.__getitem__
        self.uart = link.uart
        self.uart.write.side_effect = len
        self.enterContext(patch.object(ram57, "connect", return_value=nullcontext(link)))
        image = (b"app", [DATA], self.image, RamLayout.STANDARD)
        self.enterContext(patch.object(ram57, "_image", return_value=image))

    def run_console(self, *chunks):
        self.uart.read_until.side_effect = [*START, *chunks]
        ram57.run_ram(None, None, "mock", 1)

    def test_exact_prompts_send_each_fixed_pattern_once_per_run(self):
        for _ in range(2):
            self.uart.reset_mock()
            self.run_console(
                TX,
                b"UART RX RE",
                b"",
                b"ADY\n",
                RX,
                RING_RX,
                RING_RX,
                *RING_TX,
                *RING_TX,
                b"UART RING T\n",
                PASS,
            )
            self.assertEqual(
                self.uart.write.call_args_list,
                [call(bytes(range(64))), call(bytes(range(256)) * 2)],
            )
            self.assertEqual(self.uart.flush.call_count, 2)

    def test_only_plain_probe_component_activates_transmission(self):
        self.image["components"] = {"dma": {}}
        self.image["instances"] = {"dma_probe": {}}
        self.run_console(RX, RING_RX, PASS)
        self.uart.write.assert_not_called()

    def test_prompt_substrings_and_partial_lines_never_trigger_writes(self):
        with self.assertRaisesRegex(ConfigError, "UART RX READY.*UART RING READY"):
            self.run_console(
                TX,
                b" UART RX READY\n",
                b"UART RX READY",
                b" now\n",
                b"UART RING READY \n",
                b"x" * 256,
                RING_RX,
                *RING_TX,
                *RING_TX,
                PASS,
            )
        self.uart.write.assert_not_called()

    def test_board_pass_requires_complete_transmitted_frames(self):
        with self.assertRaisesRegex(ConfigError, "UART TX IRQ OK"):
            self.run_console(b"UART TX IRQ OK!\n", RX, RING_RX, *RING_TX, *RING_TX, PASS)
        with self.assertRaisesRegex(ConfigError, "two complete"):
            self.run_console(TX, RX, RING_RX, *RING_TX, b"UART RING TX 0\n", PASS)
        with self.assertRaisesRegex(ConfigError, "ordered"):
            self.run_console(TX, RX, RING_RX, *RING_TX, *reversed(RING_TX), PASS)

    def test_short_write_is_not_retried(self):
        self.uart.write.side_effect = [63]
        with self.assertRaisesRegex(ConfigError, "wrote 63 of 64"):
            self.run_console(RX, RX, PASS)
        self.uart.write.assert_called_once_with(bytes(range(64)))

    def test_board_failure_keeps_its_own_diagnostic(self):
        with self.assertRaisesRegex(ConfigError, "board failure"):
            self.run_console(b"SF32LB57-LCD FAIL\n")
