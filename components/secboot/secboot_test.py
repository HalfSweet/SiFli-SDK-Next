# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Bazel integration tests for //components/secboot rules and libraries."""

import os
import unittest
from pathlib import Path

from python.runfiles import runfiles

from components.secboot.cmac import aes_cmac
from components.secboot.format import (
    load_root_key,
    pad_image,
    sign_append_cmac,
    sign_dfu_cmac,
    verify_append_cmac,
    verify_dfu_cmac,
)

FILES = runfiles.Create()


def _rlocation(rel: str) -> Path:
    path = FILES.Rlocation(f"{os.environ['TEST_WORKSPACE']}/{rel}")
    assert path is not None, f"missing runfile {rel}"
    return Path(path)


class SecbootRuleTests(unittest.TestCase):
    def test_dev_root_key_matches_sf32lb57x_rom(self):
        key = load_root_key(_rlocation("components/secboot/keys/sf32lb57x_dev_root_key.bin"))
        self.assertEqual(
            key.hex(),
            "e692dfb5e8fac2437813345d1b4be2b9509de5c2f40562e6c82585810259172b",
        )
        self.assertEqual(load_root_key(), key)

    def test_rfc4493_aes128_empty_vector(self):
        key = bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c")
        self.assertEqual(aes_cmac(key, b"").hex(), "bb1d6929e95937287fa37d129b756746")

    def test_cmac_sign_dfu_image_rule_output(self):
        key = load_root_key()
        raw = _rlocation("components/secboot/test_sample.bin").read_bytes()
        signed = _rlocation("components/secboot/test_sample_dfu.bin").read_bytes()

        info, payload = verify_dfu_cmac(signed, key)
        self.assertEqual(info.block_size, 32)
        self.assertEqual(info.flags, 3)
        self.assertEqual(payload, pad_image(raw))
        self.assertEqual(signed, sign_dfu_cmac(raw, key, block_size=32, flags=3))

    def test_cmac_append_sign_rule_output(self):
        key = load_root_key()
        raw = _rlocation("components/secboot/test_sample.bin").read_bytes()
        signed = _rlocation("components/secboot/test_sample_append.bin").read_bytes()

        payload, tag = verify_append_cmac(signed, key)
        self.assertEqual(payload, raw)
        self.assertEqual(tag, aes_cmac(key, raw))
        self.assertEqual(signed, sign_append_cmac(raw, key))


if __name__ == "__main__":
    unittest.main()
