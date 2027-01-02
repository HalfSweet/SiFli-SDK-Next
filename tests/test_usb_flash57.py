# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Unit tests for SF32LB57x USB DFU RAM-patch upload and flash stub host client."""

from __future__ import annotations

import json
import lzma
import struct
import tempfile
import unittest
from io import StringIO
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import sdk
from components.secboot.format import load_root_key, sign_dfu_cmac
from tools.stub_client import (
    FRAME_DELIMITER,
    STUB_BLANK,
    STUB_CONTENT,
    STUB_DATA,
    STUB_DIGEST_OF,
    STUB_DIGESTS,
    STUB_DONE,
    STUB_E_BUSY,
    STUB_ERASE,
    STUB_ERASE_CHIP,
    STUB_ERROR,
    STUB_GAP,
    STUB_HELLO,
    STUB_INFO,
    STUB_LZMA_THUMB,
    STUB_NOR,
    STUB_OK,
    STUB_PAGE,
    STUB_PROBE,
    STUB_PROGRESS,
    STUB_RAW,
    STUB_READ,
    STUB_RESET,
    STUB_RUNNING,
    STUB_SECTOR,
    STUB_VERSION,
    STUB_WRITE,
    FrameDecoder,
    StubClient,
    StubError,
    encode_frame,
    encode_write_stream,
    sector_digest,
    thumb_decode_page,
    thumb_encode_page,
)
from tools.usb_dfu57 import (
    DFU_CONFIG_BOOT_PATCH_ADDR,
    DFU_CONFIG_ENC,
    DFU_END,
    DFU_FLASH_IMG_BOOT2,
    DFU_IMG_BODY_ENC,
    DFU_IMG_HDR_ENC,
    USB_BCD_BOOTROM,
    USB_BCD_STUB,
    USB_PID_SF32LB57,
    USB_VID_SIFLI,
    DfuError,
    resolve_usb_port,
    upload_dfu_ram_patch,
    wait_for_stub_port,
)


class FakeBootRomTransport:
    """Simulates the SF32LB57x Boot ROM USB CDC-ACM `dfu_recv` command loop."""

    def __init__(self, *, fail_on_end: bool = False, fail_on_body: int | None = None):
        self.fail_on_end = fail_on_end
        self.fail_on_body = fail_on_body
        self.closed = False
        self.rx_buf = bytearray()
        self.tx_buf = bytearray()
        self.patch_addr: int | None = None
        self.header: bytes | None = None
        self.body_chunks: list[tuple[int, bytes]] = []
        self.ended_flashid: int | None = None
        self._pending_len: int | None = None

    def reset_input_buffer(self) -> None:
        self.tx_buf.clear()

    def write(self, data: bytes) -> int:
        self.rx_buf.extend(data)
        self._process()
        return len(data)

    def flush(self) -> None:
        pass

    def read(self, size: int = 1) -> bytes:
        if not self.tx_buf:
            return b""
        out = bytes(self.tx_buf[:size])
        del self.tx_buf[:size]
        return out

    def close(self) -> None:
        self.closed = True

    def _process(self) -> None:
        while True:
            if self._pending_len is None:
                cr = self.rx_buf.find(b"\r")
                if cr < 0:
                    return
                line = bytes(self.rx_buf[:cr]).decode("ascii")
                del self.rx_buf[: cr + 1]
                assert line.startswith("dfu_recv "), line
                self._pending_len = int(line.split()[1])
            if len(self.rx_buf) < self._pending_len:
                return
            pkt = bytes(self.rx_buf[: self._pending_len])
            del self.rx_buf[: self._pending_len]
            self._pending_len = None
            self._handle_pkt(pkt)

    def _handle_pkt(self, pkt: bytes) -> None:
        cmd, item = pkt[0], pkt[1]
        body = pkt[2:]
        if cmd == DFU_CONFIG_ENC and item == DFU_CONFIG_BOOT_PATCH_ADDR:
            self.patch_addr = struct.unpack("<I", body)[0]
            # Exact SF32LB57x Boot ROM quirk: stores address, returns DFU_FAIL -> "Fail\n".
            self.tx_buf.extend(b"Fail\n")
        elif cmd == DFU_IMG_HDR_ENC and item == DFU_FLASH_IMG_BOOT2:
            self.header = body
            self.tx_buf.extend(b"OK\n")
        elif cmd == DFU_IMG_BODY_ENC and item == DFU_FLASH_IMG_BOOT2:
            offset = struct.unpack_from("<I", body, 32)[0]
            self.body_chunks.append((offset, body[36:]))
            if self.fail_on_body is not None and len(self.body_chunks) == self.fail_on_body:
                self.tx_buf.extend(b"Fail\n")
            else:
                self.tx_buf.extend(b"OK\n")
        elif cmd == DFU_END and item == DFU_FLASH_IMG_BOOT2:
            self.ended_flashid = item
            if self.fail_on_end:
                self.tx_buf.extend(b"Fail\n")
            # On success, Boot ROM jumps immediately without replying.
        else:
            self.tx_buf.extend(b"Fail\n")


class FakeFlashStubTransport:
    """In-memory mock of components/flash_stub/stub.c + writer.c over a byte stream."""

    def __init__(
        self,
        *,
        base: int = 0x12000000,
        size: int = 64 * 1024,
        probe_busy_once: bool = False,
        inject_gap_once: bool = False,
    ):
        self.base = base
        self.flash = bytearray(b"\xff" * size)
        self.probe_busy_once = probe_busy_once
        self.inject_gap_once = inject_gap_once
        self.decoder = FrameDecoder()
        self.tx = bytearray()
        self.closed = False
        self.reset_called = False
        self.write_order: list[int] = []

        self._write_tag: int | None = None
        self._write_extents: list[tuple[int, int]] = []
        self._write_stream = bytearray()
        self._write_expected_stream_len: int | None = None
        self._write_codec = 0
        self._write_props = 0
        self._dropped_gap = False

    @property
    def in_waiting(self) -> int:
        return len(self.tx)

    def reset_input_buffer(self) -> None:
        self.tx.clear()

    def write(self, data: bytes) -> int:
        for ftype, tag, payload in self.decoder.feed(data):
            self._handle(ftype, tag, payload)
        return len(data)

    def flush(self) -> None:
        pass

    def read(self, size: int = 1) -> bytes:
        if not self.tx:
            return b""
        out = bytes(self.tx[:size])
        del self.tx[:size]
        return out

    def close(self) -> None:
        self.closed = True

    def _reply(self, ftype: int, tag: int, payload: bytes = b"") -> None:
        self.tx.extend(encode_frame(ftype, tag, payload))

    def _handle(self, ftype: int, tag: int, payload: bytes) -> None:
        if ftype == STUB_HELLO:
            self._reply(
                STUB_INFO,
                tag,
                struct.pack("<6I", STUB_VERSION, 0x57000100, 2048, 255, 4096, 65536),
            )
            return
        if ftype == STUB_PROBE:
            if self.probe_busy_once:
                self.probe_busy_once = False
                self._reply(STUB_ERROR, tag, bytes([STUB_E_BUSY]))
                return
            self._reply(STUB_NOR, tag, struct.pack("<3I", self.base, len(self.flash), 0x00186085))
            return
        if ftype == STUB_DIGEST_OF:
            addr, size = struct.unpack("<2I", payload)
            out = bytearray(struct.pack("<I", addr))
            for off in range(0, size, STUB_SECTOR):
                sec = self.flash[addr - self.base + off : addr - self.base + off + STUB_SECTOR]
                out.extend(sector_digest(bytes(sec)))
            self._reply(STUB_DIGESTS, tag, bytes(out))
            return
        if ftype == STUB_READ:
            addr, size = struct.unpack("<2I", payload)
            pos = addr
            left = size
            while left > 0:
                if pos % STUB_SECTOR == 0 and left >= STUB_SECTOR:
                    rel = pos - self.base
                    if all(b == 0xFF for b in self.flash[rel : rel + STUB_SECTOR]):
                        self._reply(STUB_BLANK, tag, struct.pack("<2I", pos, STUB_SECTOR))
                        pos += STUB_SECTOR
                        left -= STUB_SECTOR
                        continue
                take = min(left, 2048)
                rel = pos - self.base
                self._reply(
                    STUB_CONTENT,
                    tag,
                    struct.pack("<I", pos) + bytes(self.flash[rel : rel + take]),
                )
                pos += take
                left -= take
            return
        if ftype == STUB_ERASE:
            for i in range(0, len(payload), 8):
                addr, size = struct.unpack_from("<2I", payload, i)
                rel = addr - self.base
                self.flash[rel : rel + size] = b"\xff" * size
            self._reply(STUB_PROGRESS, tag, struct.pack("<3IBB", 0, 0, size, STUB_DONE, 0))
            return
        if ftype == STUB_ERASE_CHIP:
            self.flash[:] = b"\xff" * len(self.flash)
            self._reply(STUB_PROGRESS, tag, struct.pack("<3IBB", 0, 0, 0, STUB_RUNNING, 0))
            self._reply(
                STUB_PROGRESS, tag, struct.pack("<3IBB", 0, 0, len(self.flash), STUB_DONE, 0)
            )
            return
        if ftype == STUB_WRITE:
            self._write_tag = tag
            self._write_extents = [
                struct.unpack_from("<2I", payload, i) for i in range(0, len(payload), 8)
            ]
            self.write_order.extend(addr for addr, _ in self._write_extents)
            self._write_stream.clear()
            self._write_expected_stream_len = None
            # Small window (2500 bytes) forces multi-window flow control in tests.
            self._reply(STUB_PROGRESS, tag, struct.pack("<3IBB", 0, 2500, 0, STUB_RUNNING, 0))
            return
        if ftype == STUB_DATA and tag == self._write_tag:
            offset = struct.unpack_from("<I", payload, 0)[0]
            chunk = payload[4:]
            if self.inject_gap_once and not self._dropped_gap and offset > 0 and chunk:
                # Simulate one dropped packet to test STUB_GAP retransmit.
                self._dropped_gap = True
                return
            if offset > len(self._write_stream):
                self._reply(
                    STUB_PROGRESS,
                    tag,
                    struct.pack(
                        "<3IBB",
                        len(self._write_stream),
                        len(self._write_stream) + 2500,
                        0,
                        STUB_GAP,
                        0,
                    ),
                )
                return
            known = len(self._write_stream) - offset
            if known < len(chunk):
                self._write_stream.extend(chunk[known:])
            if self._write_expected_stream_len is None and len(self._write_stream) >= 8:
                self._write_codec = self._write_stream[0]
                self._write_props = self._write_stream[1]
                self._write_expected_stream_len = 8 + struct.unpack_from(
                    "<I", self._write_stream, 4
                )[0]
            if (
                self._write_expected_stream_len is not None
                and len(self._write_stream) >= self._write_expected_stream_len
            ):
                self._commit_write(tag)
                return
            self._reply(
                STUB_PROGRESS,
                tag,
                struct.pack(
                    "<3IBB",
                    len(self._write_stream),
                    len(self._write_stream) + 2500,
                    0,
                    STUB_RUNNING,
                    0,
                ),
            )
            return
        if ftype == STUB_RESET:
            self.reset_called = True
            self._reply(STUB_OK, tag)
            return
        self._reply(STUB_ERROR, tag, bytes([1]))

    def _commit_write(self, tag: int) -> None:
        raw_body = bytes(self._write_stream[8 : self._write_expected_stream_len])
        if self._write_codec == STUB_RAW:
            decoded = raw_body
        else:
            p = self._write_props
            lc = p % 9
            p //= 9
            lp = p % 5
            pb = p // 5
            decoded = lzma.decompress(
                raw_body,
                format=lzma.FORMAT_RAW,
                filters=[{"id": lzma.FILTER_LZMA1, "lc": lc, "lp": lp, "pb": pb, "dict_size": 256 * 1024}],
            )
        pos = 0
        for addr, size in self._write_extents:
            chunk = bytearray(decoded[pos : pos + size])
            if self._write_codec == STUB_LZMA_THUMB:
                for off in range(0, size, STUB_PAGE):
                    chunk[off : off + STUB_PAGE] = thumb_decode_page(
                        addr + off, bytes(chunk[off : off + STUB_PAGE])
                    )
            rel = addr - self.base
            self.flash[rel : rel + size] = chunk
            pos += size
        self._reply(
            STUB_PROGRESS,
            tag,
            struct.pack("<3IBB", len(self._write_stream), len(self._write_stream) + 2500, pos, STUB_DONE, 0),
        )


class UsbDfuTests(unittest.TestCase):
    def test_upload_dfu_ram_patch_handles_rom_quirks(self):
        key = load_root_key()
        payload = bytes(range(256)) * 5  # 1280 bytes -> 3 packets at block_size=512
        signed = sign_dfu_cmac(payload, key, block_size=512)
        rom = FakeBootRomTransport()
        ticks = [0.0]

        def clock():
            ticks[0] += 0.05
            return ticks[0]

        seen_progress = []
        count = upload_dfu_ram_patch(
            "/dev/cu.usbmodem_test",
            signed,
            load_addr=0x20010000,
            root_key=key,
            serial_factory=lambda *a, **kw: rom,
            monotonic_fn=clock,
            sleep_fn=lambda _: None,
            progress=lambda cur, tot: seen_progress.append((cur, tot)),
        )
        self.assertEqual(count, 3)
        self.assertEqual(seen_progress, [(1, 3), (2, 3), (3, 3)])
        self.assertEqual(rom.patch_addr, 0x20010000)
        self.assertEqual(rom.header, signed[:328])
        self.assertEqual(rom.ended_flashid, DFU_FLASH_IMG_BOOT2)
        self.assertTrue(rom.closed)
        reconstructed = b"".join(chunk for _, chunk in rom.body_chunks)
        self.assertEqual(reconstructed, payload)

    def test_upload_dfu_ram_patch_fails_on_dfu_end_rejection(self):
        key = load_root_key()
        signed = sign_dfu_cmac(b"\x11" * 64, key)
        rom = FakeBootRomTransport(fail_on_end=True)
        with self.assertRaisesRegex(DfuError, "Boot ROM rejected"):
            upload_dfu_ram_patch(
                "/dev/cu.usbmodem_test",
                signed,
                root_key=key,
                serial_factory=lambda *a, **kw: rom,
                sleep_fn=lambda _: None,
            )

    def test_upload_dfu_ram_patch_rejects_tampered_image_before_opening_port(self):
        key = load_root_key()
        tampered = bytearray(sign_dfu_cmac(b"\x22" * 64, key))
        tampered[-1] ^= 0xFF
        opened = False

        def factory(*args, **kwargs):
            nonlocal opened
            opened = True
            return FakeBootRomTransport()

        with self.assertRaisesRegex(DfuError, "CMAC"):
            upload_dfu_ram_patch(
                "/dev/cu.usbmodem_test",
                bytes(tampered),
                root_key=key,
                serial_factory=factory,
            )
        self.assertFalse(opened)

    def test_port_resolution_and_stub_reenumeration(self):
        rom_port = SimpleNamespace(
            device="/dev/cu.usbmodem101",
            vid=USB_VID_SIFLI,
            pid=USB_PID_SF32LB57,
            product="SiFli BootROM",
            bcdDevice=USB_BCD_BOOTROM,
        )
        stub_port = SimpleNamespace(
            device="/dev/cu.usbmodem102",
            vid=USB_VID_SIFLI,
            pid=USB_PID_SF32LB57,
            product="SiFli Flash Stub",
            bcdDevice=USB_BCD_STUB,
        )
        self.assertEqual(resolve_usb_port(None, comports_fn=lambda: [rom_port]), rom_port.device)
        with self.assertRaisesRegex(DfuError, "No SiFli"):
            resolve_usb_port(None, comports_fn=lambda: [])
        with self.assertRaisesRegex(DfuError, "Multiple"):
            resolve_usb_port(None, comports_fn=lambda: [rom_port, stub_port])

        scans = [[], [rom_port], [stub_port]]
        idx = [0]
        now = [0.0]

        def scan():
            res = scans[min(idx[0], len(scans) - 1)]
            idx[0] += 1
            return res

        def clock():
            now[0] += 0.1
            return now[0]

        found = wait_for_stub_port(
            preferred_port=rom_port.device,
            probe_fn=lambda dev: dev == stub_port.device,
            comports_fn=scan,
            monotonic_fn=clock,
            sleep_fn=lambda _: None,
        )
        self.assertEqual(found, stub_port.device)


class StubProtocolTests(unittest.TestCase):
    def test_frame_codec_handles_delimiters_zeros_and_long_runs(self):
        payloads = [
            b"",
            b"\x00\x05\x00\x05\xff\xfe",
            bytes(range(256)) * 2,
            b"\xaa" * 600,
        ]
        dec = FrameDecoder()
        for tag, payload in enumerate(payloads):
            wire = encode_frame(STUB_DATA, tag, payload)
            self.assertEqual(wire[0], FRAME_DELIMITER)
            self.assertEqual(wire[-1], FRAME_DELIMITER)
            self.assertNotIn(FRAME_DELIMITER, wire[1:-1])
            # Prepend junk bytes and feed in awkward 7-byte slices.
            noisy = b"\x00\x01garbage" + wire
            out = []
            for i in range(0, len(noisy), 7):
                out.extend(dec.feed(noisy[i : i + 7]))
            self.assertEqual(out, [(STUB_DATA, tag, payload)])

        # Corrupt one byte -> frame is silently discarded.
        corrupt = bytearray(encode_frame(STUB_HELLO, 3, b"abc"))
        corrupt[3] ^= 0x01
        self.assertEqual(dec.feed(bytes(corrupt)), [])

    def test_thumb_filter_round_trip(self):
        base = 0x12020000
        page = bytearray(STUB_PAGE)
        # Fill with a mix of Thumb-2 BL instructions (0xF0xx 0xF8xx) and normal halfwords.
        for off in range(0, STUB_PAGE, 4):
            if off % 8 == 0:
                # BL with arbitrary 22-bit relative offset
                rel = (0x12345 + off * 7) & 0x3FFFFF
                page[off] = (rel >> 11) & 0xFF
                page[off + 1] = 0xF0 | ((rel >> 19) & 7)
                page[off + 2] = rel & 0xFF
                page[off + 3] = 0xF8 | ((rel >> 8) & 7)
            else:
                page[off : off + 4] = struct.pack("<I", 0x4770BF00 + off)
        encoded = thumb_encode_page(base, bytes(page))
        self.assertNotEqual(encoded, bytes(page))
        self.assertEqual(thumb_decode_page(base, encoded), bytes(page))

    def test_encode_write_stream_picks_best_codec(self):
        # Repetitive Thumb code should compress with LZMA or LZMA_THUMB.
        code = bytearray(STUB_SECTOR * 2)
        for off in range(0, len(code), 4):
            target = 0x12028000 >> 1
            rel = (target - ((0x12020000 + off + 4) >> 1)) & 0x3FFFFF
            code[off] = (rel >> 11) & 0xFF
            code[off + 1] = 0xF0 | ((rel >> 19) & 7)
            code[off + 2] = rel & 0xFF
            code[off + 3] = 0xF8 | ((rel >> 8) & 7)
        stream = encode_write_stream([(0x12020000, bytes(code))])
        codec = stream[0]
        self.assertEqual(codec, STUB_LZMA_THUMB)
        self.assertLess(len(stream), len(code) // 10)

    def test_stub_client_full_flash_cycle_with_gap_and_partial_sectors(self):
        mock = FakeFlashStubTransport(
            base=0x12000000,
            size=64 * 1024,
            probe_busy_once=True,
            inject_gap_once=True,
        )
        # Pre-populate sector 0 (unchanged tail) and sector 1 (already matching).
        mock.flash[0x800:0x1000] = b"\x5a" * 0x800
        existing_sector = bytes([i & 0xFF for i in range(STUB_SECTOR)])
        mock.flash[0x1000:0x2000] = existing_sector

        client = StubClient(mock, sleep_fn=lambda _: None)
        info = client.hello()
        self.assertEqual(info.version, STUB_VERSION)
        nor = client.probe(0x12000000)
        self.assertEqual(nor.base, 0x12000000)
        self.assertEqual(nor.size, 64 * 1024)

        # Write partial sector 0 (0..0x800), unchanged sector 1, and a 3-sector app at 0x4000.
        app_payload = bytes((i * 17 + 3) & 0xFF for i in range(STUB_SECTOR * 3))
        updated = client.write_images(
            {
                0x12000000: b"\xa5" * 0x800,
                0x12001000: existing_sector,
                0x12004000: app_payload,
            },
            verify=True,
        )
        # Sector 1 was unchanged -> only 4 sectors written (sector 0 + 3 app sectors).
        self.assertEqual(updated, 4)
        # Higher address extent (app at 0x12004000) was written BEFORE lower extent (ftab at 0x12000000).
        self.assertEqual(mock.write_order, [0x12004000, 0x12000000])
        # Unowned tail of sector 0 (0x800..0x1000) was preserved verbatim.
        self.assertEqual(client.read(0x12000000, 0x1000), b"\xa5" * 0x800 + b"\x5a" * 0x800)
        self.assertEqual(client.read(0x12004000, len(app_payload)), app_payload)
        # Blank sector readback works via STUB_BLANK.
        self.assertEqual(client.read(0x1200C000, STUB_SECTOR), b"\xff" * STUB_SECTOR)

        # Erase and chip erase.
        client.erase([(0x12000000, STUB_SECTOR)])
        self.assertEqual(client.read(0x12000000, STUB_SECTOR), b"\xff" * STUB_SECTOR)
        client.erase_chip(0x12000000)
        self.assertEqual(mock.flash, bytearray(b"\xff" * len(mock.flash)))

        client.reset()
        self.assertTrue(mock.reset_called)

    def test_stub_client_surfaces_stub_errors(self):
        mock = FakeFlashStubTransport()
        # Request an unsupported frame code to trigger STUB_ERROR.
        client = StubClient(mock, sleep_fn=lambda _: None)
        with self.assertRaises(StubError) as ctx:
            client._request(0x7F, b"", STUB_OK, timeout=0.5, retries=1, context="BAD")
        self.assertEqual(ctx.exception.code, 1)


class UsbCliTests(unittest.TestCase):
    def invoke(self, *args, expected=0):
        out, err = StringIO(), StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = sdk.main(list(args))
        self.assertEqual(code, expected, err.getvalue())
        return out.getvalue(), err.getvalue()

    def test_flash_usb_option_validation(self):
        self.invoke("flash", "sf32lb57_lcd_lvgl", "--interface", "usb", "--monitor", expected=2)
        self.invoke(
            "flash",
            "sf32lb57_lcd_lvgl",
            "--interface",
            "usb",
            "--port",
            "mock",
            "--dry-run",
            expected=2,
        )
        with tempfile.TemporaryDirectory() as tmp:
            stub_path = Path(tmp) / "stub.bin"
            stub_path.write_bytes(b"dummy")
            self.invoke("flash", "sf32lb57_lcd_lvgl", "--stub", str(stub_path), expected=2)

    def test_secboot_boot_ram_cli(self):
        key = load_root_key()
        signed = sign_dfu_cmac(b"\x33" * 256, key)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "app_sign.bin"
            path.write_bytes(signed)
            with patch("tools.usb_dfu57.upload_dfu_ram_patch", return_value=1) as upload:
                out, _ = self.invoke(
                    "secboot",
                    "boot-ram",
                    str(path),
                    "--port",
                    "/dev/cu.usbmodem999",
                    "--load-addr",
                    "0x20010000",
                    "--json",
                )
            upload.assert_called_once()
            data = json.loads(out)
            self.assertEqual(data["port"], "/dev/cu.usbmodem999")
            self.assertEqual(data["load_addr"], "0x20010000")
            self.assertEqual(data["packets"], 1)
            self.assertTrue(data["verified"])


if __name__ == "__main__":
    unittest.main()
