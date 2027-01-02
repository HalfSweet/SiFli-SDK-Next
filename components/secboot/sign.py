# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Command-line entry point for Bazel signing actions and standalone use."""

import argparse
import sys
from pathlib import Path

from .format import (
    DEFAULT_BLOCK_SIZE,
    DEFAULT_FLAGS,
    SecbootError,
    load_root_key,
    sign_append_cmac,
    sign_dfu_cmac,
    verify_append_cmac,
    verify_dfu_cmac,
)


def _add_key_arg(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--key",
        type=Path,
        default=None,
        help="Path to a 32-byte AES-256 root key. Defaults to the SF32LB57x dev root key.",
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="secboot",
        description="Sign and verify SF32LB57x AES-256-CMAC images.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_sign_dfu = sub.add_parser("sign-dfu", help="Sign a binary into an SF32LB57x CMAC DFU image.")
    p_sign_dfu.add_argument("input", type=Path, help="Input raw binary.")
    p_sign_dfu.add_argument("output", type=Path, help="Output signed DFU binary.")
    _add_key_arg(p_sign_dfu)
    p_sign_dfu.add_argument(
        "--block-size",
        type=int,
        default=DEFAULT_BLOCK_SIZE,
        help=f"Body chunk size in bytes (default: {DEFAULT_BLOCK_SIZE}).",
    )
    p_sign_dfu.add_argument(
        "--flags",
        type=int,
        default=DEFAULT_FLAGS,
        help=f"16-bit DFU header flags field (default: {DEFAULT_FLAGS}).",
    )

    p_verify_dfu = sub.add_parser("verify-dfu", help="Verify an SF32LB57x CMAC DFU image.")
    p_verify_dfu.add_argument("input", type=Path, help="Signed DFU binary.")
    _add_key_arg(p_verify_dfu)
    p_verify_dfu.add_argument(
        "--extract",
        type=Path,
        default=None,
        help="Write the verified aligned payload to this path.",
    )

    p_sign_app = sub.add_parser("sign-append", help="Append a 16-byte AES-256-CMAC tag.")
    p_sign_app.add_argument("input", type=Path, help="Input binary.")
    p_sign_app.add_argument("output", type=Path, help="Output signed binary.")
    _add_key_arg(p_sign_app)

    p_verify_app = sub.add_parser("verify-append", help="Verify a trailing 16-byte AES-256-CMAC.")
    p_verify_app.add_argument("input", type=Path, help="Signed binary.")
    _add_key_arg(p_verify_app)
    p_verify_app.add_argument(
        "--extract",
        type=Path,
        default=None,
        help="Write the verified payload (without trailing CMAC) to this path.",
    )

    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    key = load_root_key(args.key)

    if args.command == "sign-dfu":
        signed = sign_dfu_cmac(
            args.input.read_bytes(),
            key,
            block_size=args.block_size,
            flags=args.flags,
        )
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(signed)
        return 0

    if args.command == "verify-dfu":
        info, payload = verify_dfu_cmac(args.input.read_bytes(), key)
        if args.extract is not None:
            args.extract.parent.mkdir(parents=True, exist_ok=True)
            args.extract.write_bytes(payload)
        print(
            f"OK: img_len={info.img_len} block_size={info.block_size} "
            f"blocks={info.block_count} flags={info.flags:#x} "
            f"image_cmac={info.image_cmac.hex()}"
        )
        return 0

    if args.command == "sign-append":
        signed = sign_append_cmac(args.input.read_bytes(), key)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(signed)
        return 0

    if args.command == "verify-append":
        payload, tag = verify_append_cmac(args.input.read_bytes(), key)
        if args.extract is not None:
            args.extract.parent.mkdir(parents=True, exist_ok=True)
            args.extract.write_bytes(payload)
        print(f"OK: payload_len={len(payload)} cmac={tag.hex()}")
        return 0

    raise SecbootError(f"unknown command: {args.command}")


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, SecbootError) as exc:
        sys.exit(f"secboot: {exc}")
