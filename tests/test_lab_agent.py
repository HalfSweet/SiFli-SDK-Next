"""Run the HTTP protocol on loopback with simulated flash and serial hardware."""

import io
import json
import queue
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

from tools.config import ROOT

sys.path.insert(0, str(ROOT / "tools"))
from lab_agent.config import parse_runner_config
from lab_agent.firmware import FirmwareStore
from lab_agent.server import LabAgentServer
from lab_agent.testbed import LabManager
from lab_agent.transport.serial import SerialTransport
from sdk_test.agent_client import LabAgentClient
from sdk_test.errors import FirmwareError, LabAgentError
from sdk_test.firmware import read_sftool_param, unpack_package
from sdk_test.products import package_product
from sdk_test.runner import RunOptions, TestRunner


class Console:
    def __init__(self):
        self.messages = queue.Queue()
        self.opened = False

    def open(self):
        self.opened = True

    def close(self):
        self.opened = False

    def reset_rts(self):
        if not self.opened:
            raise AssertionError("reset before console open")
        self.messages.put("BOOT\nREADY\n")

    def read(self, timeout):
        try:
            return self.messages.get(timeout=timeout)
        except queue.Empty:
            return ""


def images():
    files = {"app.bin": 0x12020000, "bootloader.bin": 0x12010000, "ftab.bin": 0x12000000}
    layout = {
        "board": "sf32lb57-lcd",
        "chip": "SF32LB57",
        "base": 0x12000000,
        "files": {n: {"address": a} for n, a in files.items()},
    }
    return layout, {a: n.encode() for n, a in files.items()}


class LabAgentTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.project = ROOT / "examples/sf32lb57_lcd_coremark"

    def start(self):
        config = parse_runner_config(
            {
                "runner": {"host": "127.0.0.1", "port": 0, "console_poll": 0.01},
                "testbed": [
                    {
                        "id": "lcd",
                        "platform": "sf32lb57-lcd",
                        "console": {"port": "loop://"},
                        "flash": {"method": "sftool"},
                        "reset": {"method": "rts"},
                    }
                ],
            }
        )
        self.console = Console()
        manager = LabManager(
            config,
            console_factory=lambda _: self.console,
            firmware_root=str(self.root / "packages"),
        )
        server = LabAgentServer(manager)
        server.start_background()
        self.addCleanup(server.stop)
        self.client = LabAgentClient(server.url)
        return server.url

    @patch("sdk_test.products.checked_files", return_value=images())
    def test_package_has_only_validated_payloads_in_write_order(self, checked):
        folder = self.root / "unpacked"
        payload = package_product(str(self.project), str(self.root), {"platform": "sf32lb57-lcd"})
        checked.assert_called_once_with(self.project / "product.yaml", self.root)
        self.assertEqual(unpack_package(payload, str(folder))["platform"], "sf32lb57-lcd")
        writes = read_sftool_param(str(folder))["write_flash"]
        self.assertTrue(writes["verify"])
        self.assertEqual(
            [f["address"] for f in writes["files"]], ["0x12020000", "0x12010000", "0x12000000"]
        )
        for entry in writes["files"]:
            self.assertEqual((folder / entry["path"]).read_bytes(), entry["path"].encode())
        with self.assertRaises(FirmwareError):
            package_product(str(self.project), str(self.root), {"platform": "lab"})

    def test_manifest_must_reference_files_inside_the_package(self):
        store = FirmwareStore(root=str(self.root / "agent"), platform="sf32lb57-lcd")
        for path in ("../outside.bin", "/outside.bin", "missing.bin"):
            with self.subTest(path=path):
                payload = io.BytesIO()
                with tarfile.open(fileobj=payload, mode="w") as archive:
                    for name, obj in {
                        "firmware.json": {"platform": "sf32lb57-lcd"},
                        "sftool_param.json": {"write_flash": {"files": [{"path": path}]}},
                    }.items():
                        data = json.dumps(obj).encode()
                        info = tarfile.TarInfo(name)
                        info.size = len(data)
                        archive.addfile(info, io.BytesIO(data))
                with self.assertRaises(FirmwareError):
                    store.stage(payload.getvalue())
                self.assertEqual(store.tokens(), [])
                self.assertEqual(list(Path(store.root).iterdir()), [])

    def test_board_is_exclusive_and_group_allocation_is_atomic(self):
        self.start()
        role = {"role": "first", "platform": "sf32lb57-lcd", "fixtures": []}
        with self.assertRaises(LabAgentError):
            self.client.allocate([role, dict(role, role="second")], holder="pair")
        self.assertFalse(self.client.testbeds()[0]["busy"])
        lease = self.client.allocate([role], holder="first")
        with self.assertRaises(LabAgentError):
            self.client.allocate([role], holder="other")
        self.assertEqual(self.client.release(lease["group"], holder="first"), ["lcd"])
        self.assertFalse(self.client.testbeds()[0]["busy"])

    def test_runner_returns_board_on_success_and_flash_failure(self):
        url = self.start()
        (self.root / "testcase.yaml").write_text(
            f"tests:\n  boot:\n    project_dir: {self.project}\n"
            "    timeout: 2\n    harness_config: {record: [BOOT, READY]}\n"
        )
        options = RunOptions(
            testsuite_root=str(self.root),
            agent_url=url,
            build=False,
            out_dir=str(self.root / "out"),
        )
        with (
            patch("sdk_test.products.checked_files", return_value=images()),
            patch("tools.flash.check_target") as check,
            patch("lab_agent.transport.sftool.SftoolTransport._run", return_value="ok") as program,
            patch("lab_agent.transport.sftool.shutil.which", return_value="sftool"),
        ):
            self.assertTrue(TestRunner(options).run().ok)
            check.assert_called_once_with("loop://", "SF32LB57", 0x12000000)
            args = program.call_args.args[0]
            self.assertIn("write_flash", args)
            self.assertIn("--verify", args)
            self.assertFalse(self.console.opened)
            self.assertFalse(self.client.testbeds()[0]["busy"])
            from lab_agent.errors import TransportError

            program.side_effect = TransportError("simulated flash failure")
            with self.assertLogs("lab_agent", level="ERROR"):
                self.assertFalse(TestRunner(options).run().ok)
            self.assertFalse(self.client.testbeds()[0]["busy"])
            reports = [json.loads(p.read_text()) for p in self.root.glob("out/*/sifli.json")]
            self.assertTrue(any("simulated flash failure" in str(report) for report in reports))

    def test_reset_deasserts_rts_when_flush_fails(self):
        transport = SerialTransport("loop://")
        transport._serial = MagicMock()
        transport._serial.reset_input_buffer.side_effect = OSError("disconnected")
        with patch("lab_agent.transport.serial.time.sleep"), self.assertRaises(OSError):
            transport.reset_rts()
        self.assertFalse(transport._serial.rts)
