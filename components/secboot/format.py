# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""SF32LB57x AES-256-CMAC secure boot image formats.

Implements the two wire formats verified by the SF32LB57x Boot ROM:

1. DFU CMAC image (used for USB boot-patch and DFU downloads):
   - Header packet (328 bytes):
     - ``header_hash`` (32 bytes): ``AES-256-CMAC(root_key, header) || 0x00 * 16``
     - ``header`` (296 bytes):
       - ``img_len`` (uint32 LE): 16-byte aligned payload length
       - ``block_size`` (uint16 LE): body chunk size (default 512, max 2013)
       - ``flags`` (uint16 LE): image flags (default 1)
       - ``session_key`` (32 bytes): zero-filled (unused by SF32LB57x CMAC mode)
       - ``signature`` (256 bytes): ``AES-256-CMAC(root_key, aligned_payload) || 0x00 * 240``
   - Body packets (repeated for each slice of ``aligned_payload``):
     - ``block_hash`` (32 bytes): ``AES-256-CMAC(root_key, chunk) || 0x00 * 16``
     - ``offset`` (uint32 LE): byte offset of ``chunk`` in ``aligned_payload``
     - ``chunk`` (``<= block_size`` bytes): plaintext payload slice

2. Append CMAC image (used for flash table and BL2 authentication when ``SECEN != 0``):
   - ``payload || AES-256-CMAC(root_key, payload)``
"""

import struct
from dataclasses import dataclass
from pathlib import Path

from .cmac import CMAC_SIZE, aes_cmac, verify_aes_cmac

ROOT_KEY_SIZE = 32
ALIGN = 16
HASH_FIELD_SIZE = 32
HEADER_HASH_SIZE = HASH_FIELD_SIZE
HEADER_PREFIX_FORMAT = "<IHH"
HEADER_PREFIX_SIZE = struct.calcsize(HEADER_PREFIX_FORMAT)
SESSION_KEY_SIZE = 32
SIG_FIELD_SIZE = 256
HEADER_SIZE = HEADER_PREFIX_SIZE + SESSION_KEY_SIZE + SIG_FIELD_SIZE
HEADER_PACKET_SIZE = HEADER_HASH_SIZE + HEADER_SIZE
BODY_HEADER_SIZE = HASH_FIELD_SIZE + 4
DEFAULT_BLOCK_SIZE = 512
# SF32LB57x Boot ROM enforces: 2 + 36 + block_size < DFU_MAX_BLK_SIZE (2052).
MAX_BLOCK_SIZE = 2013
DEFAULT_FLAGS = 1

_ZERO_HASH_PAD = bytes(HASH_FIELD_SIZE - CMAC_SIZE)
_ZERO_SESSION_KEY = bytes(SESSION_KEY_SIZE)
_ZERO_SIG_PAD = bytes(SIG_FIELD_SIZE - CMAC_SIZE)


class SecbootError(ValueError):
    """Raised when an image, key, or parameter violates the SF32LB57x format."""


@dataclass(frozen=True)
class DfuImageInfo:
    """Verified metadata parsed from an SF32LB57x DFU CMAC image."""

    img_len: int
    block_size: int
    flags: int
    block_count: int
    signed_size: int
    header_cmac: bytes
    image_cmac: bytes

    def to_dict(self) -> dict[str, int | str]:
        return {
            "img_len": self.img_len,
            "block_size": self.block_size,
            "flags": self.flags,
            "block_count": self.block_count,
            "signed_size": self.signed_size,
            "header_cmac": self.header_cmac.hex(),
            "image_cmac": self.image_cmac.hex(),
        }


def default_dev_root_key_path() -> Path:
    """Return the path to the SF32LB57x Boot ROM development root key (SECEN=0).

    This key is public and built into the SF32LB57x Boot ROM for unprovisioned
    parts (``SECEN == 0``). Never use it for production devices.
    """
    return Path(__file__).resolve().parent / "keys" / "sf32lb57x_dev_root_key.bin"


def validate_root_key(key: bytes) -> bytes:
    """Ensure ``key`` is a 32-byte AES-256 root key."""
    if len(key) != ROOT_KEY_SIZE:
        raise SecbootError(f"root key must be {ROOT_KEY_SIZE} bytes, got {len(key)}")
    return key


def load_root_key(path: Path | str | None = None) -> bytes:
    """Read and validate a 32-byte AES-256 root key file.

    When ``path`` is ``None``, loads the built-in SF32LB57x development root key
    (``SECEN == 0``).
    """
    key_path = default_dev_root_key_path() if path is None else Path(path)
    return validate_root_key(key_path.read_bytes())


def pad_image(data: bytes, alignment: int = ALIGN) -> bytes:
    """Zero-pad a non-empty image payload to ``alignment`` bytes."""
    if not data:
        raise SecbootError("image payload must not be empty")
    remainder = len(data) % alignment
    if remainder:
        return data + bytes(alignment - remainder)
    return data


def sign_dfu_cmac(
    data: bytes,
    key: bytes,
    *,
    block_size: int = DEFAULT_BLOCK_SIZE,
    flags: int = DEFAULT_FLAGS,
) -> bytes:
    """Encode and sign ``data`` in the SF32LB57x AES-256-CMAC DFU format."""
    validate_root_key(key)
    if not 1 <= block_size <= MAX_BLOCK_SIZE:
        raise SecbootError(f"block_size must be in 1..{MAX_BLOCK_SIZE}, got {block_size}")
    if not 0 <= flags <= 0xFFFF:
        raise SecbootError(f"flags must be in 0..65535, got {flags}")

    aligned = pad_image(data)
    img_len = len(aligned)
    if img_len >= (1 << 32):
        raise SecbootError(f"image length {img_len} exceeds 32-bit header field")

    image_mac = aes_cmac(key, aligned)
    header = (
        struct.pack(HEADER_PREFIX_FORMAT, img_len, block_size, flags)
        + _ZERO_SESSION_KEY
        + image_mac
        + _ZERO_SIG_PAD
    )
    header_mac = aes_cmac(key, header)

    parts = [header_mac, _ZERO_HASH_PAD, header]
    for offset in range(0, img_len, block_size):
        chunk = aligned[offset : offset + block_size]
        parts.append(aes_cmac(key, chunk))
        parts.append(_ZERO_HASH_PAD)
        parts.append(struct.pack("<I", offset))
        parts.append(chunk)
    return b"".join(parts)


def verify_dfu_cmac(signed: bytes, key: bytes) -> tuple[DfuImageInfo, bytes]:
    """Verify an SF32LB57x AES-256-CMAC DFU image and return ``(info, payload)``."""
    validate_root_key(key)
    if len(signed) < HEADER_PACKET_SIZE:
        raise SecbootError(
            f"signed DFU image too short: {len(signed)} bytes (minimum {HEADER_PACKET_SIZE})"
        )

    header_hash_field = signed[:HEADER_HASH_SIZE]
    header = signed[HEADER_HASH_SIZE:HEADER_PACKET_SIZE]
    header_mac = header_hash_field[:CMAC_SIZE]
    if header_hash_field[CMAC_SIZE:] != _ZERO_HASH_PAD:
        raise SecbootError("non-zero padding in header hash field")
    if not verify_aes_cmac(key, header, header_mac):
        raise SecbootError("header CMAC verification failed")

    img_len, block_size, flags = struct.unpack_from(HEADER_PREFIX_FORMAT, header, 0)
    if img_len == 0 or img_len % ALIGN != 0:
        raise SecbootError(f"invalid aligned image length in header: {img_len}")
    if not 1 <= block_size <= MAX_BLOCK_SIZE:
        raise SecbootError(f"invalid block size in header: {block_size}")

    session_start = HEADER_PREFIX_SIZE
    sig_start = session_start + SESSION_KEY_SIZE
    if header[session_start:sig_start] != _ZERO_SESSION_KEY:
        raise SecbootError("non-zero session key field in CMAC DFU header")
    image_mac = header[sig_start : sig_start + CMAC_SIZE]
    if header[sig_start + CMAC_SIZE :] != _ZERO_SIG_PAD:
        raise SecbootError("non-zero padding in signature field")

    pos = HEADER_PACKET_SIZE
    expected_offset = 0
    block_count = 0
    chunks: list[bytes] = []

    while expected_offset < img_len:
        chunk_len = min(block_size, img_len - expected_offset)
        packet_end = pos + BODY_HEADER_SIZE + chunk_len
        if packet_end > len(signed):
            raise SecbootError(
                f"truncated body packet {block_count} at offset {expected_offset:#x}"
            )
        block_hash_field = signed[pos : pos + HASH_FIELD_SIZE]
        if block_hash_field[CMAC_SIZE:] != _ZERO_HASH_PAD:
            raise SecbootError(f"non-zero padding in block {block_count} hash field")
        (offset,) = struct.unpack_from("<I", signed, pos + HASH_FIELD_SIZE)
        if offset != expected_offset:
            raise SecbootError(
                f"block {block_count} offset mismatch: expected {expected_offset:#x}, "
                f"got {offset:#x}"
            )
        chunk = signed[pos + BODY_HEADER_SIZE : packet_end]
        if not verify_aes_cmac(key, chunk, block_hash_field[:CMAC_SIZE]):
            raise SecbootError(f"block {block_count} CMAC verification failed")
        chunks.append(chunk)
        pos = packet_end
        expected_offset += chunk_len
        block_count += 1

    if pos != len(signed):
        raise SecbootError(f"unexpected trailing bytes: {len(signed) - pos} extra bytes")

    payload = b"".join(chunks)
    if not verify_aes_cmac(key, payload, image_mac):
        raise SecbootError("whole-image CMAC verification failed")

    info = DfuImageInfo(
        img_len=img_len,
        block_size=block_size,
        flags=flags,
        block_count=block_count,
        signed_size=len(signed),
        header_cmac=header_mac,
        image_cmac=image_mac,
    )
    return info, payload


def sign_append_cmac(data: bytes, key: bytes) -> bytes:
    """Append a 16-byte AES-256-CMAC tag to ``data``."""
    validate_root_key(key)
    return data + aes_cmac(key, data)


def verify_append_cmac(signed: bytes, key: bytes) -> tuple[bytes, bytes]:
    """Verify a trailing 16-byte AES-256-CMAC tag and return ``(payload, tag)``."""
    validate_root_key(key)
    if len(signed) < CMAC_SIZE:
        raise SecbootError(
            f"signed image too short: {len(signed)} bytes (minimum {CMAC_SIZE})"
        )
    payload = signed[:-CMAC_SIZE]
    tag = signed[-CMAC_SIZE:]
    if not verify_aes_cmac(key, payload, tag):
        raise SecbootError("trailing CMAC verification failed")
    return payload, tag
