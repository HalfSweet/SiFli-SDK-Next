# Secure Boot (`components/secboot`)

[`components/secboot`](../components/secboot/) signs and verifies images in the **SF32LB57x AES-256-CMAC** formats checked by the SF32LB57x Boot ROM. It provides a Python library, Bazel build rules, and `sdk.py secboot` CLI subcommands backed by `pycryptodome` (RFC 4493 AES-CMAC).

---

## Root Keys

SF32LB57x authenticates signed images with a 32-byte (256-bit) AES root key.

- **Development root key (`SECEN == 0`)**: [`components/secboot/keys/sf32lb57x_dev_root_key.bin`](../components/secboot/keys/sf32lb57x_dev_root_key.bin) (Bazel label `//components/secboot:sf32lb57x_dev_root_key`) holds the public 32-byte key built into the SF32LB57x Boot ROM for unprovisioned parts (`e692dfb5...0259172b`). Both the Bazel rules and `sdk.py secboot` use this key by default when `--key` / `key` is omitted.
- **Production root keys (`SECEN != 0`)**: Never use the development root key on production devices. Supply a private 32-byte key file explicitly with `--key PATH` on the CLI or `key = ...` on the Bazel rule.

---

## Image Formats

All multi-byte integer fields are little-endian.

### DFU CMAC Image (`sign-dfu` / `cmac_sign_dfu_image`)

Used for SF32LB57x Boot ROM USB boot-patch and DFU downloads. The input payload must be non-empty and is zero-padded (`0x00`) to a 16-byte boundary (`aligned_payload`, length `img_len`).

#### Header Packet (328 bytes)

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| `0` | 32 | `header_hash` | `AES-256-CMAC(root_key, header)` (16 bytes) + `0x00 * 16` |
| `32` | 4 | `img_len` | Aligned payload length (`uint32`) |
| `36` | 2 | `block_size` | Body chunk size (`uint16`, `1..2013`, default `512`) |
| `38` | 2 | `flags` | Header flags (`uint16`, default `1`) |
| `40` | 32 | `session_key` | `0x00 * 32` (unused in SF32LB57x CMAC mode) |
| `72` | 256 | `signature` | `AES-256-CMAC(root_key, aligned_payload)` (16 bytes) + `0x00 * 240` |

`header` is the 296-byte slice at offsets `32..328`. The Boot ROM enforces `2 + 36 + block_size < 2052`, limiting `block_size` to at most `2013` bytes.

#### Body Packets

`aligned_payload` is split into slices of at most `block_size` bytes. Each slice at byte `offset` is preceded by a 36-byte body header:

| Offset in packet | Size | Field | Value |
| --- | --- | --- | --- |
| `0` | 32 | `block_hash` | `AES-256-CMAC(root_key, chunk)` (16 bytes) + `0x00 * 16` |
| `32` | 4 | `offset` | Byte offset of `chunk` in `aligned_payload` (`uint32`) |
| `36` | `len(chunk)` | `chunk` | Plaintext payload bytes |

### Append CMAC Image (`sign-append` / `cmac_append_sign`)

Used for ROM-verified flash tables (`ftab.bin`) and second-stage bootloaders when `SECEN != 0`. The original bytes are preserved unchanged and followed by a 16-byte tag:

```text
payload || AES-256-CMAC(root_key, payload)
```

---

## CLI Commands (`sdk.py secboot`)

```sh
# Sign a raw binary into an SF32LB57x DFU CMAC image with the default dev root key
sdk.py secboot sign-dfu app.bin -o app_sign.bin

# Sign with a custom 32-byte key and custom block size
sdk.py secboot sign-dfu app.bin -o app_sign.bin --key root_key.bin --block-size 512 --flags 1

# Verify a DFU CMAC image and extract the aligned payload
sdk.py secboot verify-dfu app_sign.bin --extract verified.bin
sdk.py secboot verify-dfu app_sign.bin --json

# Append and verify a trailing 16-byte AES-256-CMAC tag
sdk.py secboot sign-append ftab.bin -o ftab_signed.bin --key root_key.bin
sdk.py secboot verify-append ftab_signed.bin --key root_key.bin --extract ftab_raw.bin

# Upload a signed DFU RAM image (such as the USB flash stub) over SF32LB57x Boot ROM USB DFU
sdk.py secboot boot-ram app_sign.bin --port DEVICE --load-addr 0x20010000
```

---

## Bazel Rules (`//components/secboot:defs.bzl`)

Load `cmac_sign_dfu_image` and `cmac_append_sign` from `//components/secboot:defs.bzl` (or `@sifli_sdk//components/secboot:defs.bzl` in a standalone project):

```starlark
load("//components/secboot:defs.bzl", "cmac_append_sign", "cmac_sign_dfu_image")

cmac_sign_dfu_image(
    name = "app_sign",
    src = ":app",
    # Optional: defaults to //components/secboot:sf32lb57x_dev_root_key, block_size = 512, flags = 1
)

cmac_append_sign(
    name = "ftab_signed",
    src = ":ftab",
    key = ":my_root_key.bin",
)
```

Each rule produces `<name>.bin` by default (override with `out = "..."`). The SF32LB57x flash stubs expose [`//components/flash_stub/sf32lb57:app_sign`](../components/flash_stub/sf32lb57/BUILD.bazel) and [`//components/flash_stub/sf32lb57_usb:app_sign`](../components/flash_stub/sf32lb57_usb/BUILD.bazel) as pre-wired DFU CMAC targets.

---

## Tests

```sh
python3 -m unittest tests/test_secboot.py
bazel test //components/secboot:secboot_test //tests:flash_stub_test
```

`tests/test_secboot.py` verifies RFC 4493 / NIST SP 800-38B AES-CMAC vectors, DFU and append wire layouts, tamper rejection, and the `sdk.py secboot` CLI. `//components/secboot:secboot_test` checks the Bazel signing rules, and `//tests:flash_stub_test` verifies the signed `//components/flash_stub/sf32lb57:app_sign` image against `app.bin`.
