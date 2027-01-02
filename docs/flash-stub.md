# Flash Stub

[`components/flash_stub`](../components/flash_stub/) is a small program that a host loads into SRAM through the UART debug interface or the SF32LB57x Boot ROM USB DFU path to read, erase and program the NOR flash. It needs no firmware on the chip and works on a board with blank flash. The UART host side is the `turbo` module of `sftool`; the SF32LB57x USB host side lives in [`tools/usb_dfu57.py`](../tools/usb_dfu57.py) and [`tools/stub_client.py`](../tools/stub_client.py).

| Property | Value |
| --- | --- |
| Chips | SF32LB52x with NOR on MPI2 (`0x12000000`), SF32LB57x with NOR on MPI2 (`0x12000000`) or MPI3 (`0x14000000`) |
| Transports | USART1 on the debug pads (1–6 Mbaud), or USB CDC-ACM (`VID=0x38F4`, `PID=0x0001`, `bcdDevice=0x0200`) built on [`//components/cherryusb`](../components/cherryusb/) for SF32LB57x |
| Image | About 18 KB (UART) or 24 KB (USB), loaded at `0x20010000` |
| Compression | LZMA with a dictionary of up to 248 KiB and an optional filter for Thumb code |
| Verification | SHA-256 of every 4 KiB sector, calculated by the chip |

## Build

```sh
bazel build //components/flash_stub/sf32lb52:firmware //components/flash_stub/sf32lb57:firmware
bazel build //components/flash_stub/sf32lb57:app_sign
bazel build //components/flash_stub/sf32lb57_usb:firmware //components/flash_stub/sf32lb57_usb:app_sign
```

The image of each series is `app.bin` in the output directory of its package, for example `.sdk/bazel-bin/components/flash_stub/sf32lb57/app.bin` or `.sdk/bazel-bin/components/flash_stub/sf32lb57_usb/app.bin`. It starts with the vector table. `sftool` embeds the two UART images as `turbo_52X.bin` and `turbo_57X.bin`.

`//components/flash_stub/sf32lb57:app_sign` and `//components/flash_stub/sf32lb57_usb:app_sign` sign `app.bin` into `app_sign.bin` using the [SF32LB57x AES-256-CMAC DFU format](secboot.md) and the default Boot ROM development root key (`SECEN == 0`).

## USB download on SF32LB57x

To program an SF32LB57x XIP product over USB without `sftool`:

```sh
sdk.py flash sf32lb57_lcd_lvgl --interface usb --port DEVICE
# Auto-detect when a single SF32LB57x USB CDC device is attached
sdk.py flash sf32lb57_lcd_lvgl --interface usb
# Use a pre-built stub or a custom 32-byte AES-256 root key
sdk.py flash sf32lb57_lcd_lvgl --interface usb --stub app_sign.bin --root-key root_key.bin
```

The host uploads the signed `sf32lb57_usb:app_sign` image to `0x20010000` over the SF32LB57x Boot ROM USB DFU protocol (`dfu_recv <len>\r`, `DFU_CONFIG_BOOT_PATCH_ADDR`, `DFU_IMG_HDR_ENC`, `DFU_IMG_BODY_ENC`, `DFU_END`). When the stub starts, it detaches the Boot ROM USB session, raises HCLK to 240 MHz, and re-enumerates over CherryUSB CDC-ACM (`bcdDevice=0x0200`). The host then runs the same COBS/CRC-32/LZMA flash stub protocol to differentially program and SHA-256-verify NOR before issuing `RESET`.

## Load the stub

The boot ROM sets up the crystal and reads the package ID, and the stub relies on both. The host therefore halts the core while the ROM runs:

1. Clear `VC_CORERESET` in `DEMCR` and write `0xA05F0000` to `DHCSR`. With halting debug enabled, the core can stop at the reset vector, before the ROM has set up anything.
2. Request a system reset through `AIRCR`, without waiting for the reply.
3. Enter the debug interface again after about 15 ms and halt the core. The ROM of SF32LB57 runs for about 100 ms.
4. Write the image to `0x20010000` and set `SP` and `PC` from its first two words.
5. Write `0xA05F0000` to `DHCSR`, leave the debug interface and send `HELLO` until the stub answers.

The stub then selects the crystal and raises HCLK to 240 MHz, because the ROM of SF32LB52 leaves the CPU on the internal oscillator at about 25 MHz. SF32LB52 chips of the letter series [support no change of HCLK](clock.md#change-hclk) and stay at 48 MHz, where decoding can take longer than receiving. A host can send content that hardly compresses with the codec `RAW` there.

## Frames

Each frame body consists of a type, a tag, the payload and a CRC-32 of these. All integers are little-endian. The body is encoded with COBS, every byte is XORed with `0x05`, and a `0x05` stands before and after it. A frame therefore never contains the sequence that wakes the debug interface.

The CRC-32 only detects line errors. A damaged frame disappears, and the host repeats the request. Replies carry the tag of their request, so a late answer is never taken for a new one.

[`protocol.h`](../components/flash_stub/protocol.h) defines all types, codes and sizes.

| Request | Payload | Reply |
| --- | --- | --- |
| `HELLO` | — | `INFO`: protocol version, chip ID and limits |
| `BAUD` | rate | `OK` at the old rate |
| `PROBE` | address | `NOR`: base, size and JEDEC ID |
| `DIGEST_OF` | address, size | `DIGESTS`: address and up to 32 digests per frame |
| `READ` | address, size | `CONTENT` with up to 2 KiB, or `BLANK` for erased sectors |
| `ERASE` | up to 255 extents | `PROGRESS` |
| `ERASE_CHIP` | address | `PROGRESS` |
| `WRITE` | up to 255 extents | `PROGRESS` |
| `DATA` | offset, up to 2 KiB of the stream | — |
| `RESET` | — | `OK`, then a system reset |

`ERROR` with a code refuses a request. Repeating any request is safe.

## Write

A `WRITE` names whole sectors. The content of all extents follows as one stream in `DATA` frames with the tag of the `WRITE`. The stream starts with the codec, the LZMA properties, two zero bytes and the size of the rest.

Receiving, decoding, erasing and programming overlap:

```text
UART ──DMA──▶ FIFO 64 KiB ──LZMA──▶ queue 256 KiB ──▶ program pages
                                                      erase blocks ahead
```

- The stub erases as soon as it knows the extents, so a host sends `WRITE` before it has compressed the content. It uses 64 KiB, 32 KiB and 4 KiB erases, and skips blocks and pages that are blank.
- `PROGRESS` reports the bytes received without a gap, the limit up to which the host may send, and the bytes finished.
- The state `GAP` tells the host that a frame is missing. It continues from the byte after the last received one.
- An empty `DATA` frame asks for a report.

The codec `LZMA_THUMB` converts the relative targets of `BL` instructions into absolute ones before compression, page by page. Calls of one function then look the same.

## Erase the whole NOR

`ERASE_CHIP` erases the NOR that owns the address with its command for that (`0xC7`). The time depends on the device and can reach minutes, and the NOR does not tell how far it is. The stub therefore repeats `PROGRESS` every 200 ms with the state `RUNNING` and 0 finished bytes, and sets no time limit. A host waits for as long as the reports arrive and takes a stub without any answer for several seconds for gone.

The erase goes on when the host stops or resets the chip. `PROBE` then answers with the error `BUSY` until the NOR is ready, so a host repeats it.

## Write only what differs

The chip compares nothing. A host reads the digests of the target sectors, calculates those of the new content and writes the sectors that differ. Reading the digests again verifies the flash. Sectors that the new content covers only partly are completed with their old content first.

A digest is the first half of the SHA-256 of a sector. The chip reads the NOR and hashes 1 MiB in about 50 ms.

## Rates and a lost host

After `BAUD` the stub waits 150 ms for a valid frame at the new rate and otherwise returns to 1 Mbaud. It also returns when the host is silent for 3 s without waiting for an answer or an `ERASE_CHIP`, and then ends a job that waits for data. A job that has all its data continues without the host.

USB adapters limit the useful rate. Some lose part of longer replies above 3 Mbaud, and a host has to ask for the missing range again in smaller pieces. The NOR limits writing: programming and erasing take longer than receiving compressed code from about 3 Mbaud on. A 16 MiB Puya NOR in the package of SF32LB57 needs about 1.1 s to erase 1 MiB in blocks of 64 KiB and another 1.1 s to program it.

## Tests

```sh
bazel test //components/flash_stub:stub_test //tests:flash_stub_test
```

`stub_test` runs the complete stub on the host against a model of the NOR and a line that loses and damages frames. `flash_stub_test` checks the load address and the vectors of both images.
