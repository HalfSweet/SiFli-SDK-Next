# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Unit and CLI tests for components/secboot and sdk.py secboot commands."""

import json
import struct
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path

import sdk
from sdk_py_actions.errors import FatalError
from components.secboot.cmac import CMAC_SIZE, aes_cmac, verify_aes_cmac
from components.secboot.format import (
    BODY_HEADER_SIZE,
    DEFAULT_BLOCK_SIZE,
    DEFAULT_FLAGS,
    HEADER_HASH_SIZE,
    HEADER_PACKET_SIZE,
    HEADER_SIZE,
    MAX_BLOCK_SIZE,
    SecbootError,
    default_dev_root_key_path,
    load_root_key,
    pad_image,
    sign_append_cmac,
    sign_dfu_cmac,
    verify_append_cmac,
    verify_dfu_cmac,
)
from components.secboot.sign import main as sign_cli_main

DEV_ROOT_KEY_HEX = "e692dfb5e8fac2437813345d1b4be2b9509de5c2f40562e6c82585810259172b"

# Shared RFC 4493 / NIST SP 800-38B messages (0, 16, 40, and 64 bytes).
NIST_MSG_64 = bytes.fromhex(
    "6bc1bee22e409f96e93d7e117393172a"
    "ae2d8a571e03ac9c9eb76fac45af8e51"
    "30c81c46a35ce411e5fbc1191a0a52ef"
    "f69f2445df4f9b17ad2b417be66c3710"
)


class CmacPrimitiveTests(unittest.TestCase):
    def test_rfc4493_aes128_vectors(self):
        key = bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c")
        vectors = [
            (0, "bb1d6929e95937287fa37d129b756746"),
            (16, "070a16b46b4d4144f79bdd9dd04a287c"),
            (40, "dfa66747de9ae63030ca32611497c827"),
            (64, "51f0bebf7e3b9d92fc49741779363cfe"),
        ]
        for length, expected in vectors:
            with self.subTest(length=length):
                msg = NIST_MSG_64[:length]
                tag = aes_cmac(key, msg)
                self.assertEqual(tag.hex(), expected)
                self.assertTrue(verify_aes_cmac(key, msg, tag))
                flipped = bytes([tag[0] ^ 0x01]) + tag[1:]
                self.assertFalse(verify_aes_cmac(key, msg, flipped))

    def test_nist_sp800_38b_aes256_vectors(self):
        key = bytes.fromhex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4")
        vectors = [
            (0, "028962f61b7bf89efc6b551f4667d983"),
            (16, "28a7023f452e8f82bd4bf28d8c37c35c"),
            (40, "aaf3d8f1de5640c232f5b169b9c911e6"),
            (64, "e1992190549f6ed5696a2c056c315410"),
        ]
        for length, expected in vectors:
            with self.subTest(length=length):
                msg = NIST_MSG_64[:length]
                tag = aes_cmac(key, msg)
                self.assertEqual(tag.hex(), expected)
                self.assertTrue(verify_aes_cmac(key, msg, tag))

    def test_invalid_key_or_tag_length(self):
        with self.assertRaises(ValueError):
            aes_cmac(b"short", b"data")
        with self.assertRaises(ValueError):
            verify_aes_cmac(b"short", b"data", bytes(CMAC_SIZE))
        self.assertFalse(verify_aes_cmac(bytes(32), b"data", b"short"))


class DfuFormatTests(unittest.TestCase):
    def setUp(self):
        self.key = load_root_key()
        self.alt_key = bytes(range(32))

    def test_default_dev_root_key(self):
        self.assertTrue(default_dev_root_key_path().is_file())
        self.assertEqual(self.key.hex(), DEV_ROOT_KEY_HEX)
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "bad.bin"
            bad.write_bytes(bytes(16))
            with self.assertRaisesRegex(SecbootError, "32 bytes"):
                load_root_key(bad)

    def test_round_trip_and_exact_wire_layout(self):
        for size in (1, 15, 16, 17, 511, 512, 513, 1024, 1500):
            with self.subTest(size=size):
                raw = bytes((i * 37 + 11) & 0xFF for i in range(size))
                signed = sign_dfu_cmac(raw, self.key)
                aligned = pad_image(raw)
                expected_blocks = (len(aligned) + DEFAULT_BLOCK_SIZE - 1) // DEFAULT_BLOCK_SIZE
                self.assertEqual(
                    len(signed),
                    HEADER_PACKET_SIZE + expected_blocks * BODY_HEADER_SIZE + len(aligned),
                )

                # Check wire layout independently against the SF32LB57x ROM header.
                header_hash_field = signed[:HEADER_HASH_SIZE]
                header = signed[HEADER_HASH_SIZE:HEADER_PACKET_SIZE]
                self.assertEqual(len(header), HEADER_SIZE)
                self.assertEqual(header_hash_field[:CMAC_SIZE], aes_cmac(self.key, header))
                self.assertEqual(header_hash_field[CMAC_SIZE:], bytes(16))
                img_len, blk_sz, flags = struct.unpack_from("<IHH", header, 0)
                self.assertEqual((img_len, blk_sz, flags), (len(aligned), DEFAULT_BLOCK_SIZE, 1))
                self.assertEqual(header[8:40], bytes(32))
                self.assertEqual(header[40:56], aes_cmac(self.key, aligned))
                self.assertEqual(header[56:296], bytes(240))

                pos = HEADER_PACKET_SIZE
                for idx in range(expected_blocks):
                    offset = idx * DEFAULT_BLOCK_SIZE
                    chunk = aligned[offset : offset + DEFAULT_BLOCK_SIZE]
                    self.assertEqual(signed[pos : pos + 16], aes_cmac(self.key, chunk))
                    self.assertEqual(signed[pos + 16 : pos + 32], bytes(16))
                    self.assertEqual(struct.unpack_from("<I", signed, pos + 32)[0], offset)
                    self.assertEqual(signed[pos + 36 : pos + 36 + len(chunk)], chunk)
                    pos += 36 + len(chunk)
                self.assertEqual(pos, len(signed))

                info, payload = verify_dfu_cmac(signed, self.key)
                self.assertEqual(payload, aligned)
                self.assertEqual(info.img_len, len(aligned))
                self.assertEqual(info.block_size, DEFAULT_BLOCK_SIZE)
                self.assertEqual(info.flags, DEFAULT_FLAGS)
                self.assertEqual(info.block_count, expected_blocks)
                self.assertEqual(info.signed_size, len(signed))
                self.assertEqual(info.header_cmac, header_hash_field[:CMAC_SIZE])
                self.assertEqual(info.image_cmac, header[40:56])

    def test_custom_block_size_and_flags(self):
        raw = bytes(range(256)) * 10
        for block_size in (1, 16, 64, MAX_BLOCK_SIZE):
            with self.subTest(block_size=block_size):
                signed = sign_dfu_cmac(raw, self.alt_key, block_size=block_size, flags=0x1234)
                info, payload = verify_dfu_cmac(signed, self.alt_key)
                self.assertEqual(payload, raw)
                self.assertEqual(info.block_size, block_size)
                self.assertEqual(info.flags, 0x1234)

    def test_invalid_sign_parameters(self):
        with self.assertRaisesRegex(SecbootError, "empty"):
            sign_dfu_cmac(b"", self.key)
        with self.assertRaisesRegex(SecbootError, "32 bytes"):
            sign_dfu_cmac(b"abc", bytes(16))
        for bad_block in (0, -1, MAX_BLOCK_SIZE + 1):
            with self.assertRaisesRegex(SecbootError, "block_size"):
                sign_dfu_cmac(b"abc", self.key, block_size=bad_block)
        for bad_flags in (-1, 0x10000):
            with self.assertRaisesRegex(SecbootError, "flags"):
                sign_dfu_cmac(b"abc", self.key, flags=bad_flags)

    def test_tamper_detection(self):
        raw = bytes((i * 19 + 3) & 0xFF for i in range(600))
        signed = sign_dfu_cmac(raw, self.key, block_size=256)

        with self.assertRaisesRegex(SecbootError, "header CMAC"):
            verify_dfu_cmac(signed, self.alt_key)

        with self.assertRaisesRegex(SecbootError, "too short"):
            verify_dfu_cmac(signed[: HEADER_PACKET_SIZE - 1], self.key)

        with self.assertRaisesRegex(SecbootError, "truncated"):
            verify_dfu_cmac(signed[:-1], self.key)

        with self.assertRaisesRegex(SecbootError, "trailing"):
            verify_dfu_cmac(signed + b"\x00", self.key)

        mutations = [
            (0, "header CMAC"),
            (16, "header hash"),
            (HEADER_HASH_SIZE, "header CMAC"),
            (HEADER_PACKET_SIZE, "block 0 CMAC"),
            (HEADER_PACKET_SIZE + 16, "block 0 hash"),
            (HEADER_PACKET_SIZE + 32, "offset mismatch"),
            (HEADER_PACKET_SIZE + 36, "block 0 CMAC"),
            (len(signed) - 1, "block 2 CMAC"),
        ]
        for index, pattern in mutations:
            with self.subTest(index=index, pattern=pattern):
                corrupted = bytearray(signed)
                corrupted[index] ^= 0x80
                with self.assertRaisesRegex(SecbootError, pattern):
                    verify_dfu_cmac(bytes(corrupted), self.key)

        # Whole-image CMAC mismatch even when header CMAC and every block CMAC are valid.
        forged_header = bytearray(signed[HEADER_HASH_SIZE:HEADER_PACKET_SIZE])
        forged_header[40] ^= 0x01
        forged_header_hash = aes_cmac(self.key, bytes(forged_header)) + bytes(16)
        forged = forged_header_hash + bytes(forged_header) + signed[HEADER_PACKET_SIZE:]
        with self.assertRaisesRegex(SecbootError, "whole-image CMAC"):
            verify_dfu_cmac(forged, self.key)


class AppendFormatTests(unittest.TestCase):
    def setUp(self):
        self.key = load_root_key()
        self.alt_key = bytes(range(32))

    def test_append_round_trip_preserves_exact_payload(self):
        for payload in (b"", b"A", b"SiFli57x", bytes(range(64))):
            with self.subTest(length=len(payload)):
                signed = sign_append_cmac(payload, self.key)
                self.assertEqual(len(signed), len(payload) + CMAC_SIZE)
                self.assertEqual(signed[:-CMAC_SIZE], payload)
                verified_payload, tag = verify_append_cmac(signed, self.key)
                self.assertEqual(verified_payload, payload)
                self.assertEqual(tag, aes_cmac(self.key, payload))

    def test_append_tamper_detection(self):
        signed = sign_append_cmac(b"bootloader image", self.key)
        with self.assertRaisesRegex(SecbootError, "too short"):
            verify_append_cmac(bytes(CMAC_SIZE - 1), self.key)
        with self.assertRaisesRegex(SecbootError, "trailing CMAC"):
            verify_append_cmac(signed, self.alt_key)
        for idx in (0, len(signed) - 1):
            corrupted = bytearray(signed)
            corrupted[idx] ^= 0x01
            with self.assertRaisesRegex(SecbootError, "trailing CMAC"):
                verify_append_cmac(bytes(corrupted), self.key)


class StandaloneSignCliTests(unittest.TestCase):
    def test_sign_and_verify_subcommands(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            raw = root / "in.bin"
            raw_bytes = b"stub-payload-12345"
            raw.write_bytes(raw_bytes)

            dfu = root / "out_dfu.bin"
            extracted_dfu = root / "extracted_dfu.bin"
            self.assertEqual(
                sign_cli_main(["sign-dfu", str(raw), str(dfu), "--block-size", "64"]), 0
            )
            out = StringIO()
            with redirect_stdout(out):
                self.assertEqual(
                    sign_cli_main(["verify-dfu", str(dfu), "--extract", str(extracted_dfu)]), 0
                )
            self.assertIn("OK:", out.getvalue())
            self.assertEqual(extracted_dfu.read_bytes(), pad_image(raw_bytes))

            appended = root / "out_append.bin"
            extracted_app = root / "extracted_append.bin"
            self.assertEqual(sign_cli_main(["sign-append", str(raw), str(appended)]), 0)
            out = StringIO()
            with redirect_stdout(out):
                self.assertEqual(
                    sign_cli_main(
                        ["verify-append", str(appended), "--extract", str(extracted_app)]
                    ),
                    0,
                )
            self.assertIn("OK:", out.getvalue())
            self.assertEqual(extracted_app.read_bytes(), raw_bytes)


class SdkCliTests(unittest.TestCase):
    def invoke(self, *args, code=0):
        out, err = StringIO(), StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            status = sdk.main(["secboot", *map(str, args)])
        self.assertEqual(status, code, err.getvalue())
        return out.getvalue(), err.getvalue()

    def test_register_adds_secboot_group_and_commands(self):
        cli, report, _ = sdk.init_cli(["--help"])
        self.assertIn("secboot (builtin)", report.loaded)
        self.assertEqual(
            set(cli.commands["secboot"].commands),
            {"sign-dfu", "verify-dfu", "sign-append", "verify-append", "boot-ram"},
        )

    def test_dfu_sign_and_verify_cli_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            raw = root / "stub.bin"
            raw_bytes = bytes((i * 13) & 0xFF for i in range(700))
            raw.write_bytes(raw_bytes)
            signed = root / "sub/stub_sign.bin"
            extracted = root / "extracted.bin"
            custom_key = root / "custom.bin"
            custom_key.write_bytes(bytes(range(32)))

            out, _ = self.invoke(
                "sign-dfu",
                raw,
                "-o",
                signed,
                "--key",
                custom_key,
                "--block-size",
                "256",
                "--flags",
                "7",
                "--json",
            )
            sign_report = json.loads(out)
            self.assertEqual(sign_report["img_len"], len(pad_image(raw_bytes)))
            self.assertEqual(sign_report["block_size"], 256)
            self.assertEqual(sign_report["flags"], 7)
            self.assertEqual(sign_report["block_count"], 3)

            out, _ = self.invoke(
                "verify-dfu", signed, "--key", custom_key, "--extract", extracted, "--json"
            )
            verify_report = json.loads(out)
            self.assertEqual(verify_report["image_cmac"], sign_report["image_cmac"])
            self.assertEqual(verify_report["extracted"], str(extracted))
            self.assertEqual(extracted.read_bytes(), pad_image(raw_bytes))

            # Default dev key must reject image signed with custom key.
            _, err = self.invoke("verify-dfu", signed, code=FatalError.exit_code)
            self.assertIn("header CMAC", err)

    def test_append_sign_and_verify_cli_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            raw = root / "ftab.bin"
            raw.write_bytes(b"ftab-contents")
            signed = root / "ftab_signed.bin"
            extracted = root / "ftab_extracted.bin"

            out, _ = self.invoke("sign-append", raw, "-o", signed)
            self.assertIn("Signed", out)
            out, _ = self.invoke("verify-append", signed, "--extract", extracted, "--json")
            report = json.loads(out)
            self.assertEqual(report["key"], "default-dev")
            self.assertEqual(report["payload_len"], len(b"ftab-contents"))
            self.assertEqual(extracted.read_bytes(), b"ftab-contents")

            # Corrupt one byte and verify failure exit code.
            bad = bytearray(signed.read_bytes())
            bad[0] ^= 0xFF
            signed.write_bytes(bytes(bad))
            self.invoke("verify-append", signed, code=FatalError.exit_code)

    def test_cli_rejects_bad_arguments_and_empty_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            empty = root / "empty.bin"
            empty.write_bytes(b"")
            bad_key = root / "bad_key.bin"
            bad_key.write_bytes(b"short")
            out_file = root / "out.bin"

            self.invoke("sign-dfu", empty, "-o", out_file, code=FatalError.exit_code)
            self.invoke(
                "sign-dfu", empty, "-o", out_file, "--key", bad_key, code=FatalError.exit_code
            )
            self.invoke("sign-dfu", empty, "-o", out_file, "--block-size", "2014", code=2)
            self.invoke("sign-dfu", empty, code=2)


if __name__ == "__main__":
    unittest.main()
