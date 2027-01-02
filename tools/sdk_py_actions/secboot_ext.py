# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Sign and verify SF32LB57x AES-256-CMAC secure boot images."""

import json
import struct
from pathlib import Path

import click

from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.errors import FatalError
from sdk_py_actions.options import AS_JSON

EXTENSION_ID = "secboot"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None


def register(registry: CommandRegistry) -> None:
    registry.group("secboot", help="Sign and verify SF32LB57x AES-256-CMAC secure boot images.")

    key_option = {
        "names": ["-k", "--key"],
        "type": click.Path(exists=True, dir_okay=False, path_type=Path),
        "default": None,
        "help": "32-byte AES-256 root key file. Defaults to the SF32LB57x development root key "
        "(SECEN=0).",
    }
    output_option = {
        "names": ["-o", "--output"],
        "type": click.Path(dir_okay=False, path_type=Path),
        "required": True,
        "help": "Output signed binary path.",
    }
    extract_option = {
        "names": ["--extract"],
        "type": click.Path(dir_okay=False, path_type=Path),
        "default": None,
        "help": "Write the verified payload to this file.",
    }
    input_arg = {
        "names": ["input_file"],
        "type": click.Path(exists=True, dir_okay=False, path_type=Path),
        "required": True,
    }

    registry.command(
        "secboot/sign-dfu",
        sign_dfu,
        help="Sign a raw binary into the SF32LB57x AES-256-CMAC DFU format.",
        arguments=[input_arg],
        options=[
            output_option,
            key_option,
            {
                "names": ["--block-size"],
                "type": click.IntRange(1, 2013),
                "default": 512,
                "show_default": True,
                "help": "Body packet payload size in bytes.",
            },
            {
                "names": ["--flags"],
                "type": click.IntRange(0, 65535),
                "default": 1,
                "show_default": True,
                "help": "16-bit DFU header flags field.",
            },
            AS_JSON,
        ],
    )
    registry.command(
        "secboot/verify-dfu",
        verify_dfu,
        help="Verify an SF32LB57x AES-256-CMAC DFU image and optionally extract its payload.",
        arguments=[input_arg],
        options=[key_option, extract_option, AS_JSON],
    )
    registry.command(
        "secboot/sign-append",
        sign_append,
        help="Append a 16-byte AES-256-CMAC signature to a binary image.",
        arguments=[input_arg],
        options=[output_option, key_option, AS_JSON],
    )
    registry.command(
        "secboot/verify-append",
        verify_append,
        help="Verify a trailing 16-byte AES-256-CMAC signature.",
        arguments=[input_arg],
        options=[key_option, extract_option, AS_JSON],
    )
    registry.command(
        "secboot/boot-ram",
        boot_ram,
        help="Upload a CMAC-signed DFU image to SF32LB57x SRAM over Boot ROM USB DFU and run it.",
        arguments=[input_arg],
        options=[
            {
                "names": ["--port"],
                "metavar": "DEVICE",
                "default": None,
                "help": "SF32LB57x Boot ROM USB CDC port (auto-detected when omitted).",
            },
            {
                "names": ["--load-addr"],
                "default": "0x20010000",
                "show_default": True,
                "help": "SRAM load address passed to DFU_CONFIG_BOOT_PATCH_ADDR (hex or decimal).",
            },
            key_option,
            {
                "names": ["--no-verify"],
                "is_flag": True,
                "help": "Skip local CMAC verification before uploading to the Boot ROM.",
            },
            AS_JSON,
        ],
    )


def _key_label(key_path: Path | None) -> str:
    return "default-dev" if key_path is None else str(key_path)


def _write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def sign_dfu(
    sdk_ctx,
    input_file: Path,
    output: Path,
    key: Path | None,
    block_size: int,
    flags: int,
    as_json: bool,
) -> None:
    from components.secboot.cmac import CMAC_SIZE
    from components.secboot.format import (
        HEADER_HASH_SIZE,
        HEADER_PREFIX_FORMAT,
        HEADER_PREFIX_SIZE,
        SESSION_KEY_SIZE,
        SecbootError,
        load_root_key,
        sign_dfu_cmac,
    )

    try:
        root_key = load_root_key(key)
        signed = sign_dfu_cmac(
            input_file.read_bytes(),
            root_key,
            block_size=block_size,
            flags=flags,
        )
        _write_bytes(output, signed)
    except (SecbootError, OSError) as exc:
        raise FatalError(f"{input_file}: {exc}") from None

    img_len, _, _ = struct.unpack_from(HEADER_PREFIX_FORMAT, signed, HEADER_HASH_SIZE)
    block_count = (img_len + block_size - 1) // block_size
    header_cmac = signed[:CMAC_SIZE].hex()
    sig_offset = HEADER_HASH_SIZE + HEADER_PREFIX_SIZE + SESSION_KEY_SIZE
    image_cmac = signed[sig_offset : sig_offset + CMAC_SIZE].hex()
    report = {
        "input": str(input_file),
        "output": str(output),
        "key": _key_label(key),
        "img_len": img_len,
        "block_size": block_size,
        "flags": flags,
        "block_count": block_count,
        "signed_size": len(signed),
        "header_cmac": header_cmac,
        "image_cmac": image_cmac,
    }
    if as_json:
        click.echo(json.dumps(report, indent=2))
    else:
        click.echo(
            f"Signed {output}: {len(signed)} bytes "
            f"(payload {img_len} bytes, {block_count} blocks, block_size={block_size}, "
            f"image_cmac={image_cmac})"
        )


def verify_dfu(
    sdk_ctx,
    input_file: Path,
    key: Path | None,
    extract: Path | None,
    as_json: bool,
) -> None:
    from components.secboot.format import SecbootError, load_root_key, verify_dfu_cmac

    try:
        root_key = load_root_key(key)
        info, payload = verify_dfu_cmac(input_file.read_bytes(), root_key)
        if extract is not None:
            _write_bytes(extract, payload)
    except (SecbootError, OSError) as exc:
        raise FatalError(f"{input_file}: {exc}") from None

    report = {
        "input": str(input_file),
        "key": _key_label(key),
        **info.to_dict(),
    }
    if extract is not None:
        report["extracted"] = str(extract)
    if as_json:
        click.echo(json.dumps(report, indent=2))
    else:
        extra = f", extracted={extract}" if extract is not None else ""
        click.echo(
            f"Verified {input_file}: payload {info.img_len} bytes, {info.block_count} blocks, "
            f"block_size={info.block_size}, flags={info.flags:#x}, "
            f"image_cmac={info.image_cmac.hex()}{extra}"
        )


def sign_append(
    sdk_ctx,
    input_file: Path,
    output: Path,
    key: Path | None,
    as_json: bool,
) -> None:
    from components.secboot.cmac import CMAC_SIZE
    from components.secboot.format import SecbootError, load_root_key, sign_append_cmac

    try:
        root_key = load_root_key(key)
        raw = input_file.read_bytes()
        signed = sign_append_cmac(raw, root_key)
        _write_bytes(output, signed)
    except (SecbootError, OSError) as exc:
        raise FatalError(f"{input_file}: {exc}") from None

    tag = signed[-CMAC_SIZE:].hex()
    report = {
        "input": str(input_file),
        "output": str(output),
        "key": _key_label(key),
        "payload_len": len(raw),
        "signed_size": len(signed),
        "cmac": tag,
    }
    if as_json:
        click.echo(json.dumps(report, indent=2))
    else:
        click.echo(
            f"Signed {output}: {len(signed)} bytes (payload {len(raw)} bytes, cmac={tag})"
        )


def verify_append(
    sdk_ctx,
    input_file: Path,
    key: Path | None,
    extract: Path | None,
    as_json: bool,
) -> None:
    from components.secboot.format import SecbootError, load_root_key, verify_append_cmac

    try:
        root_key = load_root_key(key)
        payload, tag = verify_append_cmac(input_file.read_bytes(), root_key)
        if extract is not None:
            _write_bytes(extract, payload)
    except (SecbootError, OSError) as exc:
        raise FatalError(f"{input_file}: {exc}") from None

    report = {
        "input": str(input_file),
        "key": _key_label(key),
        "payload_len": len(payload),
        "cmac": tag.hex(),
    }
    if extract is not None:
        report["extracted"] = str(extract)
    if as_json:
        click.echo(json.dumps(report, indent=2))
    else:
        extra = f", extracted={extract}" if extract is not None else ""
        click.echo(
            f"Verified {input_file}: payload {len(payload)} bytes, cmac={tag.hex()}{extra}"
        )


def boot_ram(
    sdk_ctx,
    input_file: Path,
    port: str | None,
    load_addr: str,
    key: Path | None,
    no_verify: bool,
    as_json: bool,
) -> None:
    from components.secboot.format import SecbootError, load_root_key
    from tools.usb_dfu57 import DfuError, resolve_usb_port, upload_dfu_ram_patch

    try:
        address = int(load_addr, 0)
    except ValueError:
        raise click.BadParameter(f"invalid address {load_addr!r}", param_hint="--load-addr") from None

    try:
        root_key = None if no_verify else load_root_key(key)
        signed = input_file.read_bytes()
        resolved_port = resolve_usb_port(port)
        packets = upload_dfu_ram_patch(
            resolved_port,
            signed,
            load_addr=address,
            root_key=root_key,
        )
    except (DfuError, SecbootError, OSError) as exc:
        raise FatalError(f"{input_file}: {exc}") from None

    report = {
        "input": str(input_file),
        "port": resolved_port,
        "load_addr": hex(address),
        "packets": packets,
        "signed_size": len(signed),
        "verified": not no_verify,
    }
    if as_json:
        click.echo(json.dumps(report, indent=2))
    else:
        click.echo(
            f"Uploaded {input_file} ({len(signed)} bytes, {packets} body packets) "
            f"to {resolved_port} at {address:#010x}"
        )
