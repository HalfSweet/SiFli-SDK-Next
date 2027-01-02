# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""AES-CMAC primitives backed by pycryptodome (RFC 4493)."""

import hmac

from Crypto.Cipher import AES
from Crypto.Hash import CMAC

CMAC_SIZE = 16
AES_KEY_SIZES = (16, 24, 32)


def aes_cmac(key: bytes, data: bytes) -> bytes:
    """Compute the 16-byte RFC 4493 AES-CMAC tag for ``data`` under ``key``."""
    if len(key) not in AES_KEY_SIZES:
        raise ValueError(f"AES key must be 16, 24, or 32 bytes, got {len(key)}")
    mac = CMAC.new(key, ciphermod=AES)
    mac.update(data)
    return mac.digest()


def verify_aes_cmac(key: bytes, data: bytes, expected_tag: bytes) -> bool:
    """Verify a 16-byte AES-CMAC tag in constant time."""
    actual = aes_cmac(key, data)
    if len(expected_tag) != CMAC_SIZE:
        return False
    return hmac.compare_digest(actual, expected_tag)
