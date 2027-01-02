# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Host client for the SiFli SRAM flash stub protocol (components/flash_stub/protocol.h)."""

from __future__ import annotations

import hashlib
import lzma
import struct
import time
import zlib
from collections.abc import Callable
from dataclasses import dataclass
from typing import Any

import serial

from .config import ConfigError

# Wire constants matching components/flash_stub/protocol.h and frame.h.
STUB_VERSION = 1
STUB_SECTOR = 4096
STUB_PAGE = 256
STUB_DIGEST = 16
STUB_DATA_MAX = 2048
STUB_EXTENT_MAX = 255
STUB_FIFO = 64 * 1024
STUB_DICT = 248 * 1024
STUB_STREAM_HEADER = 8

FRAME_DELIMITER = 0x05
FRAME_BODY_MAX = 2 + 16 + STUB_DATA_MAX

# Request types
STUB_HELLO = 0x01
STUB_BAUD = 0x02
STUB_PROBE = 0x03
STUB_DIGEST_OF = 0x04
STUB_READ = 0x05
STUB_ERASE = 0x06
STUB_WRITE = 0x07
STUB_DATA = 0x08
STUB_RESET = 0x09
STUB_ERASE_CHIP = 0x0A

# Reply types
STUB_OK = 0x80
STUB_ERROR = 0x81
STUB_INFO = 0x82
STUB_NOR = 0x83
STUB_DIGESTS = 0x84
STUB_CONTENT = 0x85
STUB_BLANK = 0x86
STUB_PROGRESS = 0x87

# Error codes
STUB_E_NONE = 0
STUB_E_REQUEST = 1
STUB_E_RANGE = 2
STUB_E_NO_NOR = 3
STUB_E_BUSY = 4
STUB_E_STREAM = 5
STUB_E_TIMEOUT = 6
STUB_E_BAUD = 7

ERROR_NAMES = {
    STUB_E_NONE: "none",
    STUB_E_REQUEST: "malformed request",
    STUB_E_RANGE: "invalid address or range",
    STUB_E_NO_NOR: "no NOR flash answered",
    STUB_E_BUSY: "busy",
    STUB_E_STREAM: "corrupt write stream",
    STUB_E_TIMEOUT: "NOR operation timed out",
    STUB_E_BAUD: "unsupported baud rate",
}

# PROGRESS.state
STUB_RUNNING = 0
STUB_GAP = 1
STUB_DONE = 2
STUB_FAILED = 3

# Stream codecs
STUB_RAW = 0
STUB_LZMA = 1
STUB_LZMA_THUMB = 2


class StubError(ConfigError):
    """Raised when the flash stub rejects a command or communication fails."""

    def __init__(self, message: str, code: int | None = None):
        super().__init__(message)
        self.code = code


@dataclass(frozen=True)
class StubInfo:
    version: int
    chip_idr: int
    data_max: int
    extent_max: int
    fifo: int
    dictionary: int


@dataclass(frozen=True)
class NorInfo:
    base: int
    size: int
    jedec: int


@dataclass(frozen=True)
class StubProgress:
    received: int
    limit: int
    done: int
    state: int
    code: int


def encode_frame(frame_type: int, tag: int, payload: bytes = b"") -> bytes:
    """Encode a stub frame using COBS, XOR 0x05, trailing CRC-32 and 0x05 delimiters."""
    body = bytes((frame_type & 0xFF, tag & 0xFF)) + payload
    crc = zlib.crc32(body) & 0xFFFFFFFF
    raw = body + struct.pack("<I", crc)

    out = bytearray([FRAME_DELIMITER, 0])
    mark = 1
    for byte in raw:
        if byte != 0:
            out.append(byte ^ FRAME_DELIMITER)
        code = len(out) - mark
        if byte == 0 or code == 0xFF:
            out[mark] = code ^ FRAME_DELIMITER
            mark = len(out)
            out.append(0)
    out[mark] = (len(out) - mark) ^ FRAME_DELIMITER
    out.append(FRAME_DELIMITER)
    return bytes(out)


class FrameDecoder:
    """Incremental decoder matching frame_receive() in components/flash_stub/frame.c."""

    def __init__(self) -> None:
        self._body = bytearray()
        self._code = 0
        self._run = 0
        self._started = False
        self._bad = False

    def feed(self, data: bytes) -> list[tuple[int, int, bytes]]:
        frames: list[tuple[int, int, bytes]] = []
        for raw_byte in data:
            value = raw_byte ^ FRAME_DELIMITER
            if value == 0:
                n = len(self._body)
                if not self._bad and self._run == 0 and n >= 6:
                    expected_crc = struct.unpack_from("<I", self._body, n - 4)[0]
                    actual_crc = zlib.crc32(memoryview(self._body)[: n - 4]) & 0xFFFFFFFF
                    if actual_crc == expected_crc:
                        frames.append((self._body[0], self._body[1], bytes(self._body[2 : n - 4])))
                self._body.clear()
                self._code = 0
                self._run = 0
                self._started = False
                self._bad = False
            elif self._run > 0:
                if len(self._body) < FRAME_BODY_MAX + 4:
                    self._body.append(value)
                else:
                    self._bad = True
                self._run -= 1
            else:
                if self._started and self._code != 0xFF:
                    if len(self._body) < FRAME_BODY_MAX + 4:
                        self._body.append(0)
                    else:
                        self._bad = True
                self._started = True
                self._code = value
                self._run = value - 1
        return frames


def thumb_encode_page(address: int, page: bytes) -> bytes:
    """Convert relative Thumb BL targets to absolute targets (inverse of stub_thumb_decode)."""
    if len(page) != STUB_PAGE:
        raise ValueError(f"Expected {STUB_PAGE}-byte page, got {len(page)}")
    buf = bytearray(page)
    i = 0
    while i + 4 <= STUB_PAGE:
        if (buf[i + 1] & 0xF8) == 0xF0 and (buf[i + 3] & 0xF8) == 0xF8:
            offset = (
                ((buf[i + 1] & 7) << 19)
                | (buf[i] << 11)
                | ((buf[i + 3] & 7) << 8)
                | buf[i + 2]
            )
            target = (offset + ((address + i + 4) >> 1)) & 0x3FFFFF
            buf[i + 1] = 0xF0 | ((target >> 19) & 7)
            buf[i] = (target >> 11) & 0xFF
            buf[i + 3] = 0xF8 | ((target >> 8) & 7)
            buf[i + 2] = target & 0xFF
            i += 4
        else:
            i += 2
    return bytes(buf)


def thumb_decode_page(address: int, page: bytes) -> bytes:
    """Decode absolute Thumb BL targets back to relative targets (matches writer.c)."""
    if len(page) != STUB_PAGE:
        raise ValueError(f"Expected {STUB_PAGE}-byte page, got {len(page)}")
    buf = bytearray(page)
    i = 0
    while i + 4 <= STUB_PAGE:
        if (buf[i + 1] & 0xF8) == 0xF0 and (buf[i + 3] & 0xF8) == 0xF8:
            target = (
                ((buf[i + 1] & 7) << 19)
                | (buf[i] << 11)
                | ((buf[i + 3] & 7) << 8)
                | buf[i + 2]
            )
            offset = (target - ((address + i + 4) >> 1)) & 0x3FFFFF
            buf[i + 1] = 0xF0 | ((offset >> 19) & 7)
            buf[i] = (offset >> 11) & 0xFF
            buf[i + 3] = 0xF8 | ((offset >> 8) & 7)
            buf[i + 2] = offset & 0xFF
            i += 4
        else:
            i += 2
    return bytes(buf)


def encode_write_stream(
    extents: list[tuple[int, bytes]],
    *,
    dictionary: int = STUB_DICT,
) -> bytes:
    """Build the 8-byte header + smallest RAW/LZMA/LZMA_THUMB payload for a STUB_WRITE batch."""
    raw_chunks = bytearray()
    thumb_chunks = bytearray()
    for address, data in extents:
        if len(data) % STUB_SECTOR != 0:
            raise ValueError(f"Extent at {address:#x} is not sector-aligned ({len(data)} bytes)")
        raw_chunks.extend(data)
        for off in range(0, len(data), STUB_PAGE):
            thumb_chunks.extend(thumb_encode_page(address + off, data[off : off + STUB_PAGE]))

    raw = bytes(raw_chunks)
    lc, lp, pb = 3, 0, 2
    props = (pb * 5 + lp) * 9 + lc
    dict_size = max(4096, min(dictionary, STUB_DICT))
    filters = [{"id": lzma.FILTER_LZMA1, "lc": lc, "lp": lp, "pb": pb, "dict_size": dict_size}]

    best_codec = STUB_RAW
    best_props = 0
    best_body = raw

    for codec, source in ((STUB_LZMA, raw), (STUB_LZMA_THUMB, bytes(thumb_chunks))):
        compressed = lzma.compress(source, format=lzma.FORMAT_RAW, filters=filters)
        if len(compressed) < len(best_body):
            best_codec = codec
            best_props = props
            best_body = compressed

    return struct.pack("<BBBBI", best_codec, best_props, 0, 0, len(best_body)) + best_body


def sector_digest(data: bytes) -> bytes:
    """Return the first 16 bytes of SHA-256 matching nor_digest() in the flash stub."""
    return hashlib.sha256(data).digest()[:STUB_DIGEST]


class StubClient:
    """Synchronous client for the SiFli SRAM flash stub over USB CDC-ACM or UART."""

    def __init__(
        self,
        transport: Any,
        *,
        monotonic_fn: Callable[[], float] = time.monotonic,
        sleep_fn: Callable[[float], None] = time.sleep,
    ) -> None:
        self.transport = transport
        self._monotonic = monotonic_fn
        self._sleep = sleep_fn
        self._decoder = FrameDecoder()
        self._queue: list[tuple[int, int, bytes]] = []
        self._tag = 0
        self.info: StubInfo | None = None

    @classmethod
    def open(
        cls,
        port: str,
        *,
        baudrate: int = 1_000_000,
        serial_factory: Callable[..., Any] | None = None,
        monotonic_fn: Callable[[], float] = time.monotonic,
        sleep_fn: Callable[[float], None] = time.sleep,
    ) -> StubClient:
        factory = serial_factory or serial.Serial
        try:
            transport = factory(port, baudrate=baudrate, timeout=0.05)
        except (serial.SerialException, OSError) as exc:
            raise StubError(f"Failed to open flash stub port {port}: {exc}") from exc
        reset_in = getattr(transport, "reset_input_buffer", None)
        if reset_in is not None:
            reset_in()
        return cls(transport, monotonic_fn=monotonic_fn, sleep_fn=sleep_fn)

    def close(self) -> None:
        try:
            self.transport.close()
        except (serial.SerialException, OSError):
            pass

    def __enter__(self) -> StubClient:
        return self

    def __exit__(self, *_exc) -> None:
        self.close()

    def _next_tag(self) -> int:
        tag = self._tag
        self._tag = (self._tag + 1) & 0xFF
        return tag

    def _send(self, frame_type: int, tag: int, payload: bytes = b"") -> None:
        wire = encode_frame(frame_type, tag, payload)
        try:
            self.transport.write(wire)
            flush = getattr(self.transport, "flush", None)
            if flush is not None:
                flush()
        except (serial.SerialException, OSError) as exc:
            raise StubError(f"Stub write failed: {exc}") from exc

    def _poll_frames(self, max_read: int = 4096) -> None:
        waiting = getattr(self.transport, "in_waiting", 0)
        size = max(1, min(waiting or 512, max_read))
        try:
            chunk = self.transport.read(size)
        except (serial.SerialException, OSError) as exc:
            raise StubError(f"Stub read failed: {exc}") from exc
        if chunk:
            self._queue.extend(self._decoder.feed(chunk))

    def _recv_frame(self, expected_tag: int, timeout: float) -> tuple[int, bytes] | None:
        deadline = self._monotonic() + timeout
        while True:
            while self._queue:
                ftype, tag, payload = self._queue.pop(0)
                if tag == expected_tag:
                    return ftype, payload
            if self._monotonic() >= deadline:
                return None
            self._poll_frames()
            if not self._queue and self._monotonic() < deadline:
                self._sleep(0.002)

    def _raise_error(self, context: str, code: int) -> None:
        name = ERROR_NAMES.get(code, f"code {code}")
        raise StubError(f"{context}: stub error {code} ({name})", code=code)

    def _request(
        self,
        frame_type: int,
        payload: bytes,
        expected_reply: int,
        *,
        timeout: float = 2.0,
        retries: int = 5,
        context: str = "request",
    ) -> bytes:
        tag = self._next_tag()
        per_try = max(0.2, timeout / max(retries, 1))
        for _ in range(retries):
            self._send(frame_type, tag, payload)
            reply = self._recv_frame(tag, per_try)
            if reply is None:
                continue
            rtype, rpayload = reply
            if rtype == STUB_ERROR:
                code = rpayload[0] if rpayload else STUB_E_REQUEST
                self._raise_error(context, code)
            if rtype == expected_reply:
                return rpayload
        raise StubError(f"{context}: timed out waiting for flash stub reply")

    def hello(self, *, timeout: float = 3.0, retries: int = 10) -> StubInfo:
        payload = self._request(
            STUB_HELLO,
            b"",
            STUB_INFO,
            timeout=timeout,
            retries=retries,
            context="HELLO",
        )
        if len(payload) != 24:
            raise StubError(f"HELLO: unexpected INFO payload length {len(payload)}")
        info = StubInfo(*struct.unpack("<6I", payload))
        if info.version != STUB_VERSION:
            raise StubError(f"Unsupported flash stub protocol version {info.version}")
        self.info = info
        return info

    def probe(self, address: int, *, timeout: float = 10.0) -> NorInfo:
        deadline = self._monotonic() + timeout
        while True:
            try:
                payload = self._request(
                    STUB_PROBE,
                    struct.pack("<I", address),
                    STUB_NOR,
                    timeout=2.0,
                    retries=4,
                    context=f"PROBE {address:#x}",
                )
                break
            except StubError as exc:
                if exc.code == STUB_E_BUSY and self._monotonic() < deadline:
                    self._sleep(0.1)
                    continue
                raise
        if len(payload) != 12:
            raise StubError(f"PROBE: unexpected NOR payload length {len(payload)}")
        return NorInfo(*struct.unpack("<3I", payload))

    def digests(self, address: int, size: int, *, timeout: float = 10.0) -> list[bytes]:
        if size == 0 or (address | size) % STUB_SECTOR != 0:
            raise StubError(f"DIGEST_OF requires sector-aligned range ({address:#x}+{size:#x})")
        count = size // STUB_SECTOR
        result: list[bytes | None] = [None] * count
        cursor = address
        end = address + size
        while cursor < end:
            chunk = min(end - cursor, 32 * STUB_SECTOR)
            tag = self._next_tag()
            self._send(STUB_DIGEST_OF, tag, struct.pack("<2I", cursor, chunk))
            expected_end = cursor + chunk
            got_until = cursor
            deadline = self._monotonic() + timeout
            while got_until < expected_end:
                remaining = deadline - self._monotonic()
                if remaining <= 0:
                    raise StubError(f"DIGEST_OF {cursor:#x}: timed out")
                reply = self._recv_frame(tag, min(remaining, 1.0))
                if reply is None:
                    self._send(STUB_DIGEST_OF, tag, struct.pack("<2I", got_until, expected_end - got_until))
                    continue
                rtype, rpayload = reply
                if rtype == STUB_ERROR:
                    code = rpayload[0] if rpayload else STUB_E_REQUEST
                    self._raise_error(f"DIGEST_OF {cursor:#x}", code)
                if rtype != STUB_DIGESTS or len(rpayload) < 4:
                    continue
                addr = struct.unpack_from("<I", rpayload, 0)[0]
                body = rpayload[4:]
                if len(body) % STUB_DIGEST != 0:
                    continue
                n = len(body) // STUB_DIGEST
                for i in range(n):
                    sec_addr = addr + i * STUB_SECTOR
                    if address <= sec_addr < end:
                        result[(sec_addr - address) // STUB_SECTOR] = body[
                            i * STUB_DIGEST : (i + 1) * STUB_DIGEST
                        ]
                if addr <= got_until and addr + n * STUB_SECTOR > got_until:
                    got_until = addr + n * STUB_SECTOR
            cursor = expected_end
        return [d for d in result if d is not None]

    def read(self, address: int, size: int, *, timeout: float = 15.0) -> bytes:
        if size == 0:
            return b""
        buf = bytearray(size)
        filled = bytearray(size)
        cursor = address
        end = address + size
        while cursor < end:
            chunk = min(end - cursor, 64 * 1024)
            tag = self._next_tag()
            self._send(STUB_READ, tag, struct.pack("<2I", cursor, chunk))
            expected_end = cursor + chunk
            got_until = cursor
            deadline = self._monotonic() + timeout
            while got_until < expected_end:
                remaining = deadline - self._monotonic()
                if remaining <= 0:
                    raise StubError(f"READ {cursor:#x}: timed out")
                reply = self._recv_frame(tag, min(remaining, 1.0))
                if reply is None:
                    self._send(STUB_READ, tag, struct.pack("<2I", got_until, expected_end - got_until))
                    continue
                rtype, rpayload = reply
                if rtype == STUB_ERROR:
                    code = rpayload[0] if rpayload else STUB_E_REQUEST
                    self._raise_error(f"READ {cursor:#x}", code)
                if rtype == STUB_BLANK and len(rpayload) == 8:
                    baddr, blen = struct.unpack("<2I", rpayload)
                    start = max(baddr, address)
                    stop = min(baddr + blen, end)
                    if stop > start:
                        buf[start - address : stop - address] = b"\xff" * (stop - start)
                        filled[start - address : stop - address] = b"\x01" * (stop - start)
                    if baddr <= got_until and baddr + blen > got_until:
                        got_until = baddr + blen
                elif rtype == STUB_CONTENT and len(rpayload) >= 4:
                    caddr = struct.unpack_from("<I", rpayload, 0)[0]
                    cdata = rpayload[4:]
                    start = max(caddr, address)
                    stop = min(caddr + len(cdata), end)
                    if stop > start:
                        buf[start - address : stop - address] = cdata[
                            start - caddr : stop - caddr
                        ]
                        filled[start - address : stop - address] = b"\x01" * (stop - start)
                    if caddr <= got_until and caddr + len(cdata) > got_until:
                        got_until = caddr + len(cdata)
            cursor = expected_end
        if not all(filled):
            raise StubError(f"READ {address:#x}+{size:#x}: incomplete response")
        return bytes(buf)

    def _parse_progress(self, payload: bytes) -> StubProgress:
        if len(payload) != 14:
            raise StubError(f"Unexpected PROGRESS payload length {len(payload)}")
        return StubProgress(*struct.unpack("<3IBB", payload))

    def erase(self, extents: list[tuple[int, int]], *, timeout: float = 60.0) -> None:
        if not extents:
            return
        max_extents = self.info.extent_max if self.info else STUB_EXTENT_MAX
        for start in range(0, len(extents), max_extents):
            batch = extents[start : start + max_extents]
            payload = b"".join(struct.pack("<2I", addr, length) for addr, length in batch)
            tag = self._next_tag()
            self._send(STUB_ERASE, tag, payload)
            deadline = self._monotonic() + timeout
            while True:
                remaining = deadline - self._monotonic()
                if remaining <= 0:
                    raise StubError("ERASE: timed out")
                reply = self._recv_frame(tag, min(remaining, 1.0))
                if reply is None:
                    self._send(STUB_ERASE, tag, payload)
                    continue
                rtype, rpayload = reply
                if rtype == STUB_ERROR:
                    code = rpayload[0] if rpayload else STUB_E_REQUEST
                    self._raise_error("ERASE", code)
                if rtype != STUB_PROGRESS:
                    continue
                prog = self._parse_progress(rpayload)
                if prog.state == STUB_DONE:
                    break
                if prog.state == STUB_FAILED:
                    self._raise_error("ERASE", prog.code)

    def erase_chip(self, address: int, *, idle_timeout: float = 10.0) -> None:
        tag = self._next_tag()
        payload = struct.pack("<I", address)
        self._send(STUB_ERASE_CHIP, tag, payload)
        last_heard = self._monotonic()
        while True:
            reply = self._recv_frame(tag, 1.0)
            if reply is None:
                if self._monotonic() - last_heard > idle_timeout:
                    raise StubError("ERASE_CHIP: stub stopped reporting progress")
                self._send(STUB_ERASE_CHIP, tag, payload)
                continue
            last_heard = self._monotonic()
            rtype, rpayload = reply
            if rtype == STUB_ERROR:
                code = rpayload[0] if rpayload else STUB_E_REQUEST
                self._raise_error("ERASE_CHIP", code)
            if rtype != STUB_PROGRESS:
                continue
            prog = self._parse_progress(rpayload)
            if prog.state == STUB_DONE:
                return
            if prog.state == STUB_FAILED:
                self._raise_error("ERASE_CHIP", prog.code)

    def write_extents(
        self,
        extents: list[tuple[int, bytes]],
        *,
        timeout: float = 120.0,
        progress_cb: Callable[[int, int], None] | None = None,
    ) -> None:
        if not extents:
            return
        max_extents = self.info.extent_max if self.info else STUB_EXTENT_MAX
        data_max = self.info.data_max if self.info else STUB_DATA_MAX
        dictionary = self.info.dictionary if self.info else STUB_DICT
        chunk_max = max(1, data_max - 4)

        for start in range(0, len(extents), max_extents):
            batch = extents[start : start + max_extents]
            total_out = sum(len(data) for _, data in batch)
            write_payload = b"".join(struct.pack("<2I", addr, len(data)) for addr, data in batch)
            stream = encode_write_stream(batch, dictionary=dictionary)

            tag = self._next_tag()
            self._send(STUB_WRITE, tag, write_payload)

            deadline = self._monotonic() + timeout
            prog: StubProgress | None = None
            while prog is None:
                remaining = deadline - self._monotonic()
                if remaining <= 0:
                    raise StubError("WRITE: timed out waiting for initial PROGRESS")
                reply = self._recv_frame(tag, min(remaining, 0.5))
                if reply is None:
                    self._send(STUB_WRITE, tag, write_payload)
                    continue
                rtype, rpayload = reply
                if rtype == STUB_ERROR:
                    code = rpayload[0] if rpayload else STUB_E_REQUEST
                    self._raise_error("WRITE", code)
                if rtype == STUB_PROGRESS:
                    prog = self._parse_progress(rpayload)

            sent = 0
            last_report_req = self._monotonic()
            while True:
                if prog.state == STUB_DONE:
                    if progress_cb is not None:
                        progress_cb(total_out, total_out)
                    break
                if prog.state == STUB_FAILED:
                    self._raise_error("WRITE", prog.code)
                if prog.state == STUB_GAP:
                    sent = prog.received

                while sent < len(stream) and sent < prog.limit:
                    step = min(chunk_max, len(stream) - sent, prog.limit - sent)
                    self._send(STUB_DATA, tag, struct.pack("<I", sent) + stream[sent : sent + step])
                    sent += step
                    # Drain any asynchronous PROGRESS notifications without blocking.
                    if getattr(self.transport, "in_waiting", 0) > 0:
                        self._poll_frames()
                        while self._queue:
                            ftype, ftag, fpayload = self._queue.pop(0)
                            if ftag == tag and ftype == STUB_PROGRESS:
                                prog = self._parse_progress(fpayload)
                                if prog.state == STUB_GAP:
                                    sent = prog.received
                                    break
                                if prog.state in (STUB_DONE, STUB_FAILED):
                                    break
                        if prog.state in (STUB_DONE, STUB_FAILED):
                            break

                if prog.state in (STUB_DONE, STUB_FAILED):
                    continue

                if progress_cb is not None:
                    progress_cb(prog.done, total_out)

                remaining = deadline - self._monotonic()
                if remaining <= 0:
                    raise StubError("WRITE: timed out waiting for completion")
                reply = self._recv_frame(tag, min(remaining, 0.25))
                if reply is None:
                    if self._monotonic() - last_report_req >= 0.25:
                        # Empty STUB_DATA asks the stub for an immediate PROGRESS report.
                        self._send(STUB_DATA, tag, struct.pack("<I", sent))
                        last_report_req = self._monotonic()
                    continue
                rtype, rpayload = reply
                if rtype == STUB_ERROR:
                    code = rpayload[0] if rpayload else STUB_E_REQUEST
                    self._raise_error("WRITE", code)
                if rtype == STUB_PROGRESS:
                    prog = self._parse_progress(rpayload)

    def write_images(
        self,
        files: dict[int, bytes],
        *,
        verify: bool = True,
        progress_cb: Callable[[int, int], None] | None = None,
    ) -> int:
        """Differentially program sector-merged images and verify every sector by SHA-256."""
        if not files:
            return 0
        # Build sector map, reading existing boundary sectors to preserve unowned bytes.
        desired_sectors: dict[int, bytearray] = {}
        for address, data in sorted(files.items()):
            if not data:
                continue
            pos = 0
            while pos < len(data):
                cur_addr = address + pos
                sec_addr = cur_addr & ~(STUB_SECTOR - 1)
                sec_off = cur_addr - sec_addr
                take = min(STUB_SECTOR - sec_off, len(data) - pos)
                if sec_addr not in desired_sectors:
                    if sec_off == 0 and take == STUB_SECTOR:
                        desired_sectors[sec_addr] = bytearray(STUB_SECTOR)
                    else:
                        desired_sectors[sec_addr] = bytearray(self.read(sec_addr, STUB_SECTOR))
                desired_sectors[sec_addr][sec_off : sec_off + take] = data[pos : pos + take]
                pos += take

        # Group sector addresses into contiguous runs and fetch existing digests.
        sorted_addrs = sorted(desired_sectors)
        runs: list[tuple[int, int]] = []
        for addr in sorted_addrs:
            if runs and runs[-1][0] + runs[-1][1] == addr:
                runs[-1] = (runs[-1][0], runs[-1][1] + STUB_SECTOR)
            else:
                runs.append((addr, STUB_SECTOR))

        existing_digests: dict[int, bytes] = {}
        for run_addr, run_size in runs:
            digests = self.digests(run_addr, run_size)
            for idx, dig in enumerate(digests):
                existing_digests[run_addr + idx * STUB_SECTOR] = dig

        # Select only sectors whose 16-byte SHA-256 prefix differs.
        changed: list[tuple[int, bytes]] = []
        expected_digests: dict[int, bytes] = {}
        for addr in sorted_addrs:
            content = bytes(desired_sectors[addr])
            dig = sector_digest(content)
            expected_digests[addr] = dig
            if existing_digests.get(addr) != dig:
                changed.append((addr, content))

        if not changed:
            return 0

        # Coalesce changed sectors into contiguous extents, programming higher addresses
        # first so the lowest sector (such as the FTAB header) is committed last.
        extents: list[tuple[int, bytes]] = []
        for addr, content in changed:
            if extents and extents[-1][0] + len(extents[-1][1]) == addr:
                extents[-1] = (extents[-1][0], extents[-1][1] + content)
            else:
                extents.append((addr, content))
        extents.reverse()

        self.write_extents(extents, progress_cb=progress_cb)

        if verify:
            for ext_addr, ext_data in extents:
                actual = self.digests(ext_addr, len(ext_data))
                for idx, dig in enumerate(actual):
                    sec_addr = ext_addr + idx * STUB_SECTOR
                    if dig != expected_digests[sec_addr]:
                        raise StubError(
                            f"NOR digest verification mismatch at {sec_addr:#010x}: "
                            f"expected {expected_digests[sec_addr].hex()}, got {dig.hex()}"
                        )

        return len(changed)

    def reset(self) -> None:
        self._request(STUB_RESET, b"", STUB_OK, timeout=2.0, retries=3, context="RESET")
