"""Exercise the programmer, including interrupted or inconsistent transfers, without USB."""

import contextlib
import io
import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

from tools.config import ConfigError
from tools.flash import _tool, flash, sectors
from tools.pack import digest
from tools.project import Product


class FlashTest(unittest.TestCase):
    def test_programmer_comes_from_active_path(self):
        with patch("tools.flash.shutil.which", return_value="/active/sftool"):
            self.assertEqual(_tool(), "/active/sftool")
        with (
            patch("tools.flash.shutil.which", return_value=None),
            self.assertRaisesRegex(ConfigError, "default SDK profile"),
        ):
            _tool()

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.product = Product(self.folder, "")
        self.base, self.erase = 0x12000000, 4096
        self.before = bytes(range(256)) * 96
        self.device = bytearray(self.before)
        self.payload = {
            self.base: b"table",
            self.base + 0x2000: b"boot",
            self.base + 0x4000: b"app" * 1500,
        }
        self.desc = desc = {
            "board": "sf32lb57-lcd",
            "chip": "SF32LB57",
            "base": self.base,
            "erase_size": self.erase,
            "size": len(self.before),
            "files": {
                key + ".bin": {"address": addr, "length": len(data), "sha256": digest(data)}
                for key, (addr, data) in zip(
                    ("ftab", "bootloader", "app"), self.payload.items(), strict=True
                )
            },
        }
        self.dump = self.folder / "baseline.bin"
        self.dump.write_bytes(self.before)
        self.fault = None
        self.writes = []
        self.reads = 0
        self.link = MagicMock()
        self.link.__enter__.return_value.identify.return_value = self.base + 0x4000
        self.connect = MagicMock(return_value=self.link)
        for mock in (
            patch("tools.flash.checked_files", return_value=(desc, self.payload)),
            patch("tools.flash.connect", self.connect),
            patch("tools.flash._tool", return_value="sftool"),
            patch("tools.flash.subprocess.run", side_effect=self.command),
            patch("tools.flash.subprocess.check_output", return_value="sftool 0.2.7"),
            contextlib.redirect_stdout(io.StringIO()),
        ):
            mock.__enter__()
            self.addCleanup(mock.__exit__, None, None, None)

    def command(self, cmd, check, timeout):
        self.assertTrue(check)
        self.assertNotIn("erase_flash", cmd)
        if "read_flash" in cmd:
            self.reads += 1
            path, plan = cmd[-1].rsplit("@", 1)
            self.assertEqual(plan, f"{self.base:#x}:{len(self.device):#x}")
            if self.writes and self.fault == "corrupt":
                self.device[0x1000] ^= 1
            Path(path).write_bytes(self.device[:5] if self.fault == "short" else self.device)
        else:
            self.assertEqual(cmd[cmd.index("write_flash") + 1], "--verify")
            if not list(self.folder.rglob("original-*.bin")):
                for dest in cmd[cmd.index("--verify") + 1 :]:
                    path, addr = dest.rsplit("@", 1)
                    addr = int(addr, 0)
                    self.assertEqual(Path(path).read_bytes(), self.payload[addr])
                    self.writes.append(addr - self.base)
                return
            self.assertEqual(next(self.folder.rglob("original-*.bin")).read_bytes(), self.before)
            for dest in cmd[cmd.index("--verify") + 1 :]:
                path, addr = dest.rsplit("@", 1)
                start = int(addr, 0) - self.base
                payload = Path(path).read_bytes()
                self.assertEqual(len(payload), self.erase)
                self.writes.append(start)
                self.device[start : start + self.erase] = payload
                if self.fault == "interrupted":
                    raise subprocess.CalledProcessError(1, cmd)

    def program(self):
        flash(self.product, self.folder, "mock", baseline=self.dump)

    def test_partial_sector_preservation_backup_and_noop(self):
        self.program()
        self.assertEqual(self.writes, [0x5000, 0x4000, 0x2000, 0])
        for i in (0x1000, 0x3000):
            self.assertEqual(self.device[i : i + self.erase], self.before[i : i + self.erase])
        self.assertEqual(self.device[0x5200:], self.before[0x5200:])
        report = json.loads(next(self.folder.rglob("readback.json")).read_bytes())
        self.assertEqual(report["after_sha256"], digest(self.device))
        restored = bytearray(self.device)
        for f in self.folder.rglob("restore-*.bin"):
            offset = int(f.stem.split("-")[1], 0) - self.base
            restored[offset : offset + self.erase] = f.read_bytes()
        self.assertEqual(restored, self.before)
        self.writes.clear()
        flash(self.product, self.folder, "mock", backup=True)
        self.assertFalse(self.writes)

    def test_direct_programming_avoids_backup_and_readback(self):
        flash(self.product, self.folder, "mock")
        self.assertEqual(self.writes, [0x4000, 0x2000, 0])
        self.writes.clear()
        flash(self.product, self.folder, "mock", app_only=True)
        self.assertEqual(self.writes, [0x4000])
        # A blank or foreign layout accepts the full image set, but not a lone application.
        self.link.__enter__.return_value.identify.return_value = 0
        flash(self.product, self.folder, "mock")
        self.writes.clear()
        with self.assertRaisesRegex(ConfigError, "boot vector"):
            flash(self.product, self.folder, "mock", app_only=True)
        self.assertFalse(self.writes)
        self.assertEqual(self.reads, 0)
        self.assertFalse((self.folder / "out").exists())

    def test_app_only_also_clears_the_update_records(self):
        raw, address = b"\xff" * self.erase, self.base + 0x3000
        self.payload[address] = raw
        self.desc["files"]["otadata.bin"] = {
            "address": address,
            "length": len(raw),
            "sha256": digest(raw),
        }
        flash(self.product, self.folder, "mock", app_only=True)
        self.assertEqual(self.writes, [0x4000, 0x3000])

    def test_dry_run_is_offline(self):
        flash(self.product, self.folder, None, dry_run=True)
        self.connect.assert_not_called()

    def test_layout_change_requires_matching_backup(self):
        with self.assertRaisesRegex(ConfigError, "different existing"):
            flash(self.product, self.folder, "mock", backup=True)
        self.device[42] ^= 1
        with self.assertRaisesRegex(ConfigError, "differs"):
            self.program()
        self.assertFalse(self.writes)

    def test_short_read_and_overlap(self):
        self.fault = "short"
        with self.assertRaisesRegex(ConfigError, "short NOR read"):
            self.program()
        self.assertFalse(self.writes)
        for attempted in ({0: b"AAAA", 3: b"A"}, {-1: b"X"}, {len(self.before): b"X"}):
            with self.assertRaisesRegex(ConfigError, "out-of-range"):
                sectors(self.before, 0, self.erase, attempted)

    def test_interrupted_program_keeps_original(self):
        self.fault = "interrupted"
        with self.assertRaises(subprocess.CalledProcessError):
            self.program()
        self.assertEqual(next(self.folder.rglob("original-*.bin")).read_bytes(), self.before)
        self.assertFalse(list(self.folder.rglob("readback.json")))

    def test_full_read_detects_damage_in_unwritten_sector(self):
        self.fault = "corrupt"
        with self.assertRaisesRegex(ConfigError, "verification failed at 0x12001000"):
            self.program()
