# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""SF32LB57x Boot ROM USB DFU RAM-patch uploader and USB CDC port helpers."""

from __future__ import annotations

import struct
import time
from collections.abc import Callable
from dataclasses import dataclass
from typing import Any

import serial
from serial.tools.list_ports import comports

from components.secboot.format import (
    BODY_HEADER_SIZE,
    HEADER_HASH_SIZE,
    HEADER_PACKET_SIZE,
    HEADER_PREFIX_FORMAT,
    SecbootError,
    verify_dfu_cmac,
)

from .config import ConfigError

USB_VID_SIFLI = 0x38F4
USB_PID_SF32LB57 = 0x0001
USB_BCD_BOOTROM = 0x0100
USB_BCD_STUB = 0x0200

DFU_IMG_HDR_ENC = 1
DFU_IMG_BODY_ENC = 2
DFU_CONFIG_ENC = 3
DFU_END = 4

DFU_CONFIG_BOOT_PATCH_ADDR = 11
DFU_FLASH_IMG_BOOT2 = 9

DEFAULT_PATCH_ADDR = 0x20010000
DFU_MAX_BLK_SIZE = 2052


class DfuError(ConfigError):
    """Raised when the SF32LB57x Boot ROM USB DFU transfer fails."""


@dataclass(frozen=True)
class UsbPortInfo:
    device: str
    vid: int | None
    pid: int | None
    product: str | None = None
    bcd_device: int | None = None


def find_sifli_usb_ports(comports_fn: Callable[[], list[Any]] | None = None) -> list[UsbPortInfo]:
    """Return all currently attached SiFli SF32LB57x USB CDC-ACM serial ports."""
    scanner = comports_fn or comports
    matches: list[UsbPortInfo] = []
    for entry in scanner():
        if getattr(entry, "vid", None) == USB_VID_SIFLI and (
            getattr(entry, "pid", None) == USB_PID_SF32LB57
        ):
            matches.append(
                UsbPortInfo(
                    device=entry.device,
                    vid=entry.vid,
                    pid=entry.pid,
                    product=getattr(entry, "product", None),
                    bcd_device=getattr(entry, "bcdDevice", None),
                )
            )
    matches.sort(key=lambda item: item.device)
    return matches


def resolve_usb_port(
    port: str | None,
    *,
    comports_fn: Callable[[], list[Any]] | None = None,
) -> str:
    """Resolve an explicit USB CDC port or auto-select when exactly one SiFli USB port exists."""
    if port:
        return port
    matches = find_sifli_usb_ports(comports_fn)
    if not matches:
        raise DfuError(
            "No SiFli SF32LB57x USB CDC port found (VID=0x38F4 PID=0x0001). "
            "Put the board in USB download mode or specify --port DEVICE."
        )
    if len(matches) > 1:
        names = ", ".join(item.device for item in matches)
        raise DfuError(f"Multiple SiFli USB ports found ({names}); select one with --port DEVICE.")
    return matches[0].device


def _read_dfu_reply(
    transport: Any,
    *,
    timeout: float,
    monotonic_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> bytes:
    deadline = monotonic_fn() + timeout
    buf = bytearray()
    while monotonic_fn() < deadline:
        try:
            chunk = transport.read(64)
        except (serial.SerialException, OSError):
            return bytes(buf)
        if chunk:
            buf.extend(chunk)
            if b"OK" in buf or b"Fail" in buf:
                return bytes(buf)
        else:
            sleep_fn(0.005)
    return bytes(buf)


def send_dfu_packet(
    transport: Any,
    payload: bytes,
    *,
    accept_fail: bool = False,
    expect_reply: bool = True,
    timeout: float = 5.0,
    monotonic_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> bytes:
    """Send one Boot ROM `dfu_recv <len>\\r` packet and validate the ROM status reply."""
    if len(payload) >= DFU_MAX_BLK_SIZE:
        raise DfuError(f"DFU packet length {len(payload)} reaches ROM limit {DFU_MAX_BLK_SIZE}")
    header = f"dfu_recv {len(payload)}\r".encode("ascii")
    try:
        transport.write(header)
        transport.write(payload)
        flush = getattr(transport, "flush", None)
        if flush is not None:
            flush()
    except (serial.SerialException, OSError) as exc:
        raise DfuError(f"USB DFU write failed: {exc}") from exc

    reply = _read_dfu_reply(
        transport,
        timeout=timeout if expect_reply else min(timeout, 0.4),
        monotonic_fn=monotonic_fn,
        sleep_fn=sleep_fn,
    )
    if b"Fail" in reply:
        if accept_fail:
            return reply
        raise DfuError(f"Boot ROM rejected DFU packet ({reply.decode('ascii', 'replace').strip()})")
    if b"OK" in reply:
        return reply
    if not expect_reply:
        # On DFU_END verification success, the Boot ROM jumps immediately to the RAM image
        # without writing "OK\n", dropping the USB link.
        return reply
    raise DfuError("Timed out waiting for Boot ROM DFU response")


def _parse_signed_dfu_packets(
    signed_image: bytes, root_key: bytes | None
) -> tuple[bytes, list[bytes]]:
    if len(signed_image) < HEADER_PACKET_SIZE:
        raise DfuError(f"Signed DFU image is too small ({len(signed_image)} bytes)")
    if root_key is not None:
        try:
            verify_dfu_cmac(signed_image, root_key)
        except SecbootError as exc:
            raise DfuError(f"Signed DFU image failed local CMAC verification: {exc}") from exc
    img_len, block_size, _flags = struct.unpack_from(
        HEADER_PREFIX_FORMAT, signed_image, HEADER_HASH_SIZE
    )
    if img_len == 0 or block_size == 0:
        raise DfuError(f"Invalid DFU header fields (img_len={img_len}, block_size={block_size})")
    header = signed_image[:HEADER_PACKET_SIZE]
    body = signed_image[HEADER_PACKET_SIZE:]
    packets: list[bytes] = []
    pos = 0
    remaining = img_len
    while remaining > 0:
        chunk = min(block_size, remaining)
        pkt_len = BODY_HEADER_SIZE + chunk
        if pos + pkt_len > len(body):
            raise DfuError("Signed DFU image is truncated inside body packets")
        packets.append(body[pos : pos + pkt_len])
        pos += pkt_len
        remaining -= chunk
    if pos != len(body):
        raise DfuError(f"Signed DFU image has {len(body) - pos} unexpected trailing bytes")
    return header, packets


def upload_dfu_ram_patch(
    port: str,
    signed_image: bytes,
    *,
    load_addr: int = DEFAULT_PATCH_ADDR,
    root_key: bytes | None = None,
    timeout: float = 5.0,
    serial_factory: Callable[..., Any] | None = None,
    monotonic_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
    progress: Callable[[int, int], None] | None = None,
) -> int:
    """Upload a CMAC-signed DFU image to SF32LB57x SRAM and trigger Boot ROM execution.

    Returns the number of body packets sent before DFU_END.
    """
    if load_addr < 0 or load_addr > 0xFFFFFFFF:
        raise DfuError(f"Invalid load address: {load_addr:#x}")
    header, packets = _parse_signed_dfu_packets(signed_image, root_key)
    factory = serial_factory or serial.Serial

    try:
        transport = factory(port, baudrate=1_000_000, timeout=0.05)
    except (serial.SerialException, OSError) as exc:
        raise DfuError(f"Failed to open USB DFU port {port}: {exc}") from exc

    try:
        reset_in = getattr(transport, "reset_input_buffer", None)
        if reset_in is not None:
            reset_in()

        # Step 1: Configure RAM destination address. The SF32LB57x Boot ROM stores
        # g_boot_patch_addr correctly but leaves return status at DFU_FAIL, so it replies
        # with "Fail\n" even on success.
        cfg_pkt = struct.pack("<BBI", DFU_CONFIG_ENC, DFU_CONFIG_BOOT_PATCH_ADDR, load_addr)
        send_dfu_packet(
            transport,
            cfg_pkt,
            accept_fail=True,
            timeout=timeout,
            monotonic_fn=monotonic_fn,
            sleep_fn=sleep_fn,
        )

        # Step 2: Send 328-byte CMAC-signed image header for BOOT2 RAM slot (flashid=9).
        hdr_pkt = struct.pack("<BB", DFU_IMG_HDR_ENC, DFU_FLASH_IMG_BOOT2) + header
        send_dfu_packet(
            transport,
            hdr_pkt,
            timeout=timeout,
            monotonic_fn=monotonic_fn,
            sleep_fn=sleep_fn,
        )

        # Step 3: Send each CMAC-verified body packet.
        body_prefix = struct.pack("<BB", DFU_IMG_BODY_ENC, DFU_FLASH_IMG_BOOT2)
        total = len(packets)
        for index, pkt in enumerate(packets, start=1):
            send_dfu_packet(
                transport,
                body_prefix + pkt,
                timeout=timeout,
                monotonic_fn=monotonic_fn,
                sleep_fn=sleep_fn,
            )
            if progress is not None:
                progress(index, total)

        # Step 4: Trigger full-image CMAC check and jump to load_addr.
        end_pkt = struct.pack("<BB", DFU_END, DFU_FLASH_IMG_BOOT2)
        send_dfu_packet(
            transport,
            end_pkt,
            expect_reply=False,
            timeout=timeout,
            monotonic_fn=monotonic_fn,
            sleep_fn=sleep_fn,
        )
    finally:
        try:
            transport.close()
        except (serial.SerialException, OSError):
            pass

    return len(packets)


def wait_for_stub_port(
    preferred_port: str | None = None,
    *,
    timeout: float = 10.0,
    settle_delay: float = 0.25,
    probe_fn: Callable[[str], bool] | None = None,
    comports_fn: Callable[[], list[Any]] | None = None,
    monotonic_fn: Callable[[], float] = time.monotonic,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> str:
    """Wait for the SF32LB57x USB flash stub to enumerate after Boot ROM handoff."""
    deadline = monotonic_fn() + timeout
    if settle_delay > 0:
        sleep_fn(settle_delay)

    while monotonic_fn() < deadline:
        candidates: list[str] = []
        usb_ports = find_sifli_usb_ports(comports_fn)
        # Prefer ports that explicitly advertise the stub product string or bcdDevice 0x0200.
        stub_ports = [
            p.device
            for p in usb_ports
            if p.bcd_device == USB_BCD_STUB
            or (p.product is not None and "stub" in p.product.lower())
        ]
        for dev in stub_ports:
            if dev not in candidates:
                candidates.append(dev)
        if preferred_port and preferred_port not in candidates:
            if not usb_ports or any(p.device == preferred_port for p in usb_ports):
                candidates.append(preferred_port)
        for p in usb_ports:
            if p.device not in candidates:
                candidates.append(p.device)

        if probe_fn is None:
            if candidates:
                return candidates[0]
        else:
            for dev in candidates:
                if probe_fn(dev):
                    return dev
        sleep_fn(0.1)

    raise DfuError(
        f"Timed out after {timeout:.1f}s waiting for the SF32LB57x USB flash stub to enumerate."
    )
