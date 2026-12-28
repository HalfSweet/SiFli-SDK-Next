# Flash, Boot & Benchmarking

SiFli SDK Next supports persistent **NOR Flash Execute-In-Place (XIP)** products with declarative partition tables and a second-stage bootloader, as well as volatile **SRAM execution** over UART debug for rapid iteration and benchmarking.

---

## Build one SF32LB57-LCD application in both modes

The [SF32LB57-LCD LVGL application](../examples/sf32lb57_lcd_lvgl/) supports both modes from one manifest and one `BUILD.bazel`. Run these commands from the SDK root. They require no hardware.

```sh
cd examples/sf32lb57_lcd_lvgl
sdk.py plan --json
sdk.py build
sdk.py flash --dry-run
sdk.py -B build/sram build --mode sram
cd ../..
```

| [Boot mode](build-and-configuration.md#select-the-boot-mode) | Application code | Files to use in this example |
| --- | --- | --- |
| `xip` (SF32LB57-LCD default) | MPI2 NOR at `0x12020000` | `build/flash.json` describes the matching `ftab.bin`, `bootloader.bin` and `app.bin` |
| `sram` | HCPU SRAM at `0x20010000` | `build/sram/firmware.bin` and `firmware.manifest.json` form the volatile bundle |

Each mode produces its own `firmware_app.elf` and `firmware.plan.json`. Use the ELF and binaries from the same build. The two versions of `app.bin` have different link addresses. The `-B` option keeps both sets available. Without it the latest successful build replaces the previous files in `build/`.

## Partition Table v3 (`ptab.yaml`)

In XIP mode the [boot resolver](../tools/boot.py) adds the SDK’s second-stage bootloader (BL2). The SDK locates the HCPU factory application and BL2 partitions by their ROM roles, so the application partition can have a name other than `main`. The application uses the `hcpu_ram_data` data window and BL2 uses `bootloader_ram_data`. The application declares its own images and components in [`product.yaml`](../examples/sf32lb57_lcd_lvgl/product.yaml). The [SF32LB57-LCD partition table](../components/boards/sf32lb57-lcd/ptab.yaml) defines the factory application and calibration partitions.

```yaml
version: 3
chip: SF32LB57GYD7N6
partitions:
  - {name: calibration, type: data, subtype: calibration, region: mpi2, offset: 0x8000, size: 8KB}
  - {name: main, type: app, subtype: factory, core: HCPU, region: mpi2, offset: 0x20000, size: 7MB}
```

The [component schema](../components/ptab/schema.json) accepts integer byte counts, hexadecimal strings, and binary multiples such as `64K` or `7MB`. SiliconSchema supplies the address windows and the devices fitted to the package. A standalone table can describe additional devices in `memory` using `mpi` or `sdmmc`, a device `type` and an optional `size`. NAND devices may specify `block_size`. A product must match the selected board's installed hardware.

### Project overlays

The resolver materializes [chip defaults](../components/ptab/defaults.py) before applying overlays. The [RGB example](../examples/sf32lb57_lcd_flash/ptab.overlay.yaml) places the application's writable data and stack in the SRAM that BL2 releases when it branches to the application.

```yaml
partitions:
  - {op: override, name: hcpu_ram_data, offset: 0x20000, size: 64KB}
```

For SF32LB57-LCD, the [project resolver](../components/ptab/project.py) applies `ptab.overlay.yaml`, `sf32lb57x/ptab.overlay.yaml` and `sf32lb57-lcd/ptab.overlay.yaml` in that order. The last directory carries the name of the selected board. For a [project board](build-and-configuration.md#authoring-a-project-board) it is separate from `components/boards/<board>/ptab.yaml`, which holds the board's own table. Every layer is optional. Bazel watches both present and absent paths. Use `op: override` to require an existing name or `op: add` to require a new name. Omitting `op` selects the operation by name. An addition needs `type`, `region`, `offset` and `size`. Overrides merge `attrs` by key and replace lists and `exec` as a unit. Set an optional field to `null` to remove it.

A project that owns the whole layout can supply a replacement `ptab.yaml`. The most specific file wins, with board, chip and project root in descending priority. Combining a replacement and overlays is an error.

### Addresses and lifetimes

The [PTAB resolver](../components/ptab/resolve.py) computes the programming address, the ROM copy destination and the CPU execution address separately. The [linker helpers](../components/ptab/link.py) select core-specific windows, including ACPU SBUS addresses, secondary `.rom<N>` images and resource section selectors.

| SF32LB57-LCD default partition | Region | Offset | Capacity | Used by |
| --- | --- | --- | --- | --- |
| `flash_table` | MPI2 NOR | `0x0` | `0x8000` | ROM and BL2 |
| `bootloader` | MPI2 NOR | `0x10000` | `0x10000` | BL2 executes at `0x20020000` |
| `main` | MPI2 NOR | `0x20000` | `0x700000` | HCPU application executes at `0x12020000` |
| `bootloader_ram_data` | HPSYS SRAM | `0x40000` | `0x10000` | BL2 data |
| `hcpu_ram_data` | HPSYS SRAM | `0x0` | `0x6fc00` | Application data |
| `psram_data` | MPI1 PSRAM | `0x0` | `0x1000000` | SiP memory window |

The resource planner checks physical RAM and per-core address views. The `boot` lifetime includes ROM scratch memory and BL2 code and data. The `application` lifetime begins at the one-way BL2 handoff. A range can be reused across those two lifetimes. Concurrent cores cannot own the same RAM. Unqualified reservations, IPC, mailboxes, XIP code and stored images remain occupied throughout. A standalone SRAM bundle keeps its reservations for the entire run.

### Inspecting the effective layout

In an XIP project, `sdk.py ptab usage` and `sdk.py ptab export` use the [selected target](build-and-configuration.md#project-and-target-selection). SRAM mode skips partition tables and overlays. Use `sdk.py plan --mode sram` to inspect SRAM ranges. When using `--file` for a standalone table, omit the project, preset and mode.

```sh
sdk.py ptab usage sf32lb57_lcd_flash
sdk.py ptab usage sf32lb57_lcd_ble --json
sdk.py ptab export sf32lb57_lcd_flash -o effective.yaml
sdk.py ptab usage --file effective.yaml --strict
```

Usage counts the union of the PTAB windows. A gap in the report may still be reserved by the SoC profile. Use `sdk.py plan PRODUCT --json` to inspect the image bindings, lifetimes and board reservations.

[`partition_table()`](../components/ptab/defs.bzl) emits the effective YAML as `:ptab`. The `:ptab_layout` and `:ptab_bootloader_layout` libraries provide separate `ptab.h` views with the corresponding `CODE_START_ADDR` and `CODE_SIZE`. Partition macros include storage addresses, capacities, offsets, memory types, aliases, integer attributes, execution windows and FAL entries for applications, filesystems and FlashDB databases.

The generic v3 tools handle NOR, NAND, SD storage, PSRAM and multiple cores. The [NOR product](../components/nor/layout.py) binds a bare-metal SRAM BL2 and one HCPU XIP factory image to the installed NOR. The programmer handles SF32LB57 boards that boot from NOR on MPI2 or MPI3 and SF32LB52 boards that boot from NOR on MPI2. It uses the `erase_size` of the board profile. Bluetooth products embed the LCPU ROM extension in the HCPU application.

---

## Flash Table (`ftab.bin`) & Second-Stage Bootloader (BL2)

### ROM Flash Table

The [FTAB rule](../components/ftab/defs.bzl) passes the resolved `plan["ptab"]`, `bootloader.bin` and `app.bin` to the [Python generator](../components/ftab/generate.py). The generator checks image sizes, alignment, initial stack pointers and Thumb reset vectors before writing the `0x2C10`-byte `ftab.bin`. The unsigned factory profile stores partition capacities in the image headers. The programming manifest records the exact byte counts. The FTAB rule accepts optional DFU and extended image payloads through `extra_images`, a mapping from partition names to binary targets.

The [format definition](../components/ftab/format.py) describes the ROM table with packed little-endian `ctypes` structures and 32-bit addresses. It defines the magic, partition descriptors, image headers and running-image pointers. The Python generator uses these definitions directly. Bazel runs [`header.py`](../components/ftab/header.py) to generate the private `wire_format.h` offsets and constants for the [FTAB reader](../components/ftab/ftab.c).

### Reading the Table in C

The [FTAB reader API](../components/ftab/ftab.h) accepts either mapped NOR or a buffer containing the table. Pass the original NOR address even when the buffer is a copy, because the ROM stores absolute addresses in the table.

This example checks the HCPU descriptor against the XIP application layout. It depends on `//components/ftab` and the product's `:ptab_layout` library.

```c
#include "components/ftab/ftab.h"
#include "ptab.h"

bool app_matches_layout(const void *data, size_t size)
{
    sf_ftab_info_t app;
    return sf_ftab_read_image(data, size, SF_TABLE_BASE, SF_FTAB_HCPU, &app) &&
           app.base == SF_APP_BASE && app.exec_base == SF_APP_BASE &&
           app.capacity == SF_APP_CAPACITY;
}
```

On success, `sf_ftab_info_t` contains the storage address (`base`), partition `capacity`, execution address (`exec_base`) and image header `length`. Select `SF_FTAB_BOOTLOADER` to read the BL2 descriptor.

### BL2 Bootloader (`//components/bootloader`)

The [SDK BL2](../components/bootloader/bootloader.c) runs from SRAM. With the default layout of SF32LB57-LCD and SF32LB52-LCD, startup proceeds in six steps.

1. The SoC ROM reads the table at NOR offset `0x0` and copies the bootloader from NOR offset `0x10000` into HCPU SRAM at `0x20020000`.
2. BL2 reads the HCPU descriptor through the FTAB library and checks it against the product layout.
3. On SF32LB52, BL2 switches the HCPU to the 48 MHz crystal. The ROM of this chip leaves it on an uncalibrated RC oscillator at about half that frequency. If the crystal does not start, BL2 stops as for a failed check.
4. BL2 locks DLL2 at 288 MHz and switches the NOR to **96 MHz** on MPI2 of SF32LB57 or **72 MHz** on MPI3 and on SF32LB52. The NOR then has a clock of its own, so the application can [change HCLK](clock.md).
5. BL2 [checks the application image](#application-image-check). With [update slots](#update-slots) it first selects one.
6. BL2 clears `MSPLIM`, loads the application's initial MSP and branches to its XIP `Reset_Handler`.

**BL2 and the application must come from the same SDK build.** BL2 requires the [image seal](#application-image-check) and accepts only the initial MSP of the application layout it was built for, which is the start of the application's [retained window](runtime-and-memory.md#linker-layout-guarantees-firmwareldtpl). After updating the SDK or changing the application's RAM layout, run `sdk.py flash` without `--app-only` to program both. An [update](storage.md#contract) installed by the application keeps the BL2 and has to match it.

If a check fails, BL2 writes `BL2 INVALID APP` to `USART1` and does not start the application. Recover the board with a complete `sdk.py flash`, because `--app-only` and `run --mode sram` need a running application.

### Application Image Check

The [packer](../tools/pack.py) seals every XIP `app.bin`. It pads the image to four bytes and stores a magic, the length and a checksum in reserved Cortex-M vectors. All fields are little-endian 32-bit words.

| Offset in `app.bin` | Content |
| --- | --- |
| `0x20` (vector 8) | Magic `SFI1` (`0x31494653`) |
| `0x24` (vector 9) | Image length in bytes |
| `0x28` (vector 10) | CRC-32/ISO-HDLC of the image with this word as zero, equal to `zlib.crc32` |

BL2 compares the initial MSP with the product layout and checks that the reset vector lies inside the image. It then reads the complete image from NOR and compares the CRC-32. The seal exists only in `app.bin`. The vectors in `firmware_app.elf` stay zero, so a tool that programs the ELF directly produces an image that BL2 rejects. The BL2 image and SRAM applications carry no seal.

The CRC-32 detects incomplete writes and damaged flash. It is not authentication: anyone who can write the NOR can also compute a valid checksum.

The check runs on every start and takes time in proportion to the image size. On SF32LB57-LCD, where BL2 reads the NOR at 96 MHz, a 500 KB application adds about 0.3 seconds.

A custom second-stage loader can link `//components/bootloader:image` and call [`sf_image_check()`](../components/bootloader/image.h) with its own read function.

### Update Slots

A partition table with an `app` / `ota` and a `data` / `otadata` partition gives BL2 a choice between two copies of the application. See [Updates](storage.md#updates) for the partitions and the application API. Products without these partitions get a BL2 without this code.

Each of the two `otadata` sectors holds one [record](../components/ota/record.h) with a sequence number, a slot and a checksum. The valid record with the highest number decides.

| Deciding record | BL2 starts |
| --- | --- |
| None | Factory slot |
| New | The slot in the record, after marking the record as tried |
| Tried, not confirmed | The other slot |
| Confirmed | The slot in the record |

For each candidate BL2 maps the slot to the application's link address with the address alias of the MPI controller and then checks the image through that mapping, so the checked bytes are the ones that execute. A slot that fails the check is never started, and BL2 tries the other one. The alias stays set while the application runs. [`flash`](../components/flash/partitions.h) reads it to find the running slot, which it never erases or writes.

BL2 loads from outside both slots, and the ROM table lists only the factory slot. The alias registers follow the vendor bootloader. They are [tested on SF32LB57-LCD](storage.md#check-updates-on-your-board). It is unknown whether every kind of reset clears them. BL2 sets them on each start, but the BL2 of a product without update slots does not. Remove the power once after replacing a product that has update slots with one that has none.

### NOR Product and Programming Manifest

The [SF32LB57-LCD flash example](../examples/sf32lb57_lcd_flash/BUILD.bazel) uses [`firmware_application`](../bazel/application.bzl) with its application image. In XIP mode this calls [`nor_product`](../components/nor/defs.bzl), which assembles the PTAB layout, SDK BL2, factory application, ROM table and programming manifest. In SRAM mode the same application uses the SoC's default SRAM ranges or a [project SRAM layout](build-and-configuration.md#optional-sram-layout-sramyaml).

Run `sdk.py build sf32lb57_lcd_flash` from the SDK root to place the complete programming set in `examples/sf32lb57_lcd_flash/build/`. In a standalone NOR project, run `sdk.py build` and look in `build/`. Use [`-B PATH`](build-and-configuration.md#firmware-output-directory) before the command to select another destination.

Run these commands from the SDK root to build individual targets or the complete set. Inspect the outputs through the [`.sdk/bazel-bin` link](build-and-configuration.md#workspace-cache-and-cleanup) under `.sdk/bazel-bin/examples/sf32lb57_lcd_flash/`.

```sh
bazel build //examples/sf32lb57_lcd_flash:ptab //examples/sf32lb57_lcd_flash:ptab_header
bazel build //examples/sf32lb57_lcd_flash:ftab
bazel build //examples/sf32lb57_lcd_flash:firmware
```

In a standalone NOR project the equivalent labels are `//:ptab`, `//:ptab_header`, `//:ftab` and `//:firmware`. Building `:ftab` builds both images needed for validation. The complete product includes the following files.

- `generated/ptab.yaml` contains the effective table, including defaults and overlay changes.
- `firmware.plan.json` contains the resolved layout.
- `ftab.bin`, `bootloader.bin` and `app.bin` hold the bytes to program. A product with [update slots](#update-slots) also has a blank `otadata.bin`, which selects the factory slot. Each linked image also has a `firmware_<id>.elf` for debugging.
- The [manifest generator](../components/nor/manifest.py) writes the chip series, exact NOR addresses, byte counts and SHA-256 digests to `flash.json`. For a Bluetooth product it verifies that `lcpu.bin` appears exactly once in `app.bin` and records its offset and load address in `embedded`.

---

## Programming NOR Flash (`sdk.py flash`)

`sdk.py flash` programs any SF32LB57 product that boots from NOR on MPI2 or MPI3 and any SF32LB52 product that boots from NOR on MPI2, including products for [project boards](build-and-configuration.md#authoring-a-project-board). Programming requires XIP mode. The CLI rejects `flash --mode sram` before opening a port. For XIP, `sdk.py flash` builds the selected product, extracts the binaries from the ELFs, regenerates `ftab.bin` and `flash.json` in memory and checks them against the build outputs. A dry run stops here. For example, `sdk.py -B out/nor flash sf32lb57_lcd_flash --dry-run` builds and verifies the files in `out/nor/` without opening a device.

When programming a board, the tool first reads the chip ID over UART debug. It accepts every package of the product's chip series and refuses the other series. It also refuses to program an MPI2 product into the chip of Mosaico or an MPI3 product into the chip of SF32LB57-LCD. Writes then proceed from **highest address to lowest** (`app.bin` → `bootloader.bin` → `ftab.bin` last) via `sftool` at 1 Mbaud. After writing, `sftool` compares the CRC-32 of each image in NOR with the file. A mismatch fails the command.

```sh
export PORT=/dev/cu.wchusbserialXXXXXXXX

# Inspect exact addresses, lengths, and SHA-256 hashes without touching hardware
sdk.py flash sf32lb57_lcd_flash --dry-run

# Program the complete NOR image set (app.bin, bootloader.bin, ftab.bin)
sdk.py flash sf32lb57_lcd_flash --port "$PORT"

# Program, restart the board and show its console until Ctrl-C
sdk.py flash sf32lb57_lcd_flash --port "$PORT" --monitor

# Update the application only, in the factory slot. The installed FTAB and BL2 must come from the same SDK build and layout
sdk.py flash sf32lb57_lcd_flash --port "$PORT" --app-only

# Back up current NOR contents, preserve unowned partial sectors, and read everything back
sdk.py flash sf32lb57_lcd_flash --port "$PORT" --backup

# Require an inspected NOR dump baseline before permitting FTAB layout changes
sdk.py flash sf32lb57_lcd_flash --port "$PORT" --baseline /path/to/baseline.bin
```

The commands differ in what they require from the firmware already on the board.

| Command | Requirement before writing |
| --- | --- |
| `flash --port` | None. The complete set also programs a blank board or replaces a different layout. |
| `flash --app-only` | The running firmware's vector table is at the new application's address. The tool waits up to 5 seconds for a restarted board to reach it. |
| `flash --backup` | The flash table in NOR matches the new `ftab.bin`. |
| `flash --baseline` | The NOR contents equal the supplied dump. |

With [update slots](#update-slots), both `flash` and `flash --app-only` write `app.bin` to the factory slot and clear the update records, so the board starts the new image. The `ota` slot keeps its contents.

A complete `flash` replaces whatever firmware runs on the board behind `--port`, so check the port when several boards are connected. `--backup` and `--baseline` save the original NOR range, the changed sectors and their checksums under `out/<board>/backups/before-flash-<timestamp>/` in the workspace.

Programming a blank board or a chip package other than those of SF32LB57-LCD, SF32LB52-LCD and Mosaico is not qualified on hardware.

---

## Volatile SRAM Execution & Debug Probing

For rapid edit-build-run cycles without wearing or modifying NOR flash, `sdk.py probe` and `sdk.py run` communicate over the SF32LB57x 1 Mbaud UART debug link (`tools/serial57.py`, `tools/ram57.py`):

```sh
# Inspect connected board IDR, CPUID, and current VTOR
sdk.py probe --port "$PORT"

# Load into HCPU SRAM, execute, verify, then reset into the installed NOR firmware
sdk.py run sf32lb57_lcd --mode sram --port "$PORT"
sdk.py run sf32lb57_lcd_psram --mode sram --port "$PORT"
sdk.py run sf32lb57_lcd_async --mode sram --port "$PORT"
```

### How the RAM Runner Works

The application links `//components/boards/sf32lb57-lcd:runner` or `:blink_runner` for the UART handoff and terminal markers. Only the RGB runner reports `AW9523 ID=23` and exposes the verified edge count. A project that only selects `board: sf32lb57-lcd` can use its own startup and debugger instead.

A [project board](build-and-configuration.md#authoring-a-project-board) can link `//components/boards/sf32lb57-lcd:runner` when its USB-UART connects to the ROM console on USART1 and wires RTS to reset. The runner accepts only the chip IDs of SF32LB57-LCD and Mosaico because the load sequence depends on ROM state.

The [SF32LB57x platform](../components/soc/sf32lb57x/platform.yaml) supplies the default HCPU SRAM layout. The runner accepts that layout and a smaller [custom layout](build-and-configuration.md#optional-sram-layout-sramyaml). The code window includes the vector table and all loadable bytes. The initial stack pointer is 256 bytes below the end of writable RAM, at the start of the [retained window](runtime-and-memory.md#linker-layout-guarantees-firmwareldtpl).

| Layout | Code start | Code size | RAM start | RAM size | Initial MSP |
| --- | --- | --- | --- | --- | --- |
| Small custom | `0x20010000` | `0x10000` | `0x20020000` | `0x10000` | `0x2002ff00` |
| Platform default | `0x20010000` | `0x40000` | `0x20050000` | `0x2f800` | `0x2007f700` |

Both layouts leave the first 64 KiB for ROM and the top 2 KiB for IPC. Before opening the port the runner checks the selected layout against the ELF, reset vector, stack pointer, payload size and status symbols. It then performs the following steps.

1. Verifies chip IDs (`IDR=0xC2051C01` on SF32LB57-LCD or `0xC2050F01` on Mosaico, `CPUID=0x410FD214`), halts HCPU in ROM, and checks handoff clock assumptions (48 MHz).
2. Uploads the firmware payload to HCPU SRAM in 256-byte verified chunks, sets MSP and PC, resumes execution, and transmits `'Z'` to hand `USART1` to the application console.
3. Streams console output (supplying host-side UART test traffic automatically for `dma_probe` targets such as `sf32lb57_lcd_async`).
4. Re-enters debug mode to verify `VTOR`, fault registers (`CFSR == 0`, `HFSR == 0`), `sf_exit_status == 0`, and optional component-specific telemetry.
5. Resets the board via RTS and confirms the installed NOR firmware resumes cleanly.

For `sf32lb57_lcd_ble`, `sf32lb57_lcd_gatt` and `sf32lb57_lcd_coremark` in XIP mode, `sdk.py run <product> --port "$PORT"` resets the board via RTS and checks the installed firmware through the console and registers. This command expects a matching image already in NOR. Other SF32LB57-LCD applications use `flash` for persistent installation or `run --mode sram` for a temporary load with the UART runner. The independent `dual` SRAM bundle needs an external loader.

---

## CoreMark Benchmarking (`//components/coremark`)

`components/coremark` measures **EEMBC CoreMark** (default version **1.02**) with the Cortex-M33 DWT cycle counter (`CYCCNT`) on bare-metal targets. The [standalone example](../examples/sf32lb57_lcd_coremark/deps.MODULE.bazel) can use a [custom source](build-and-configuration.md#third-party-sources). For a compatible archive or checkout, include [`log.patch`](../components/coremark/log.patch) or provide an equivalent `ee_printf` implementation that routes formatted output to `sf_coremark_report`.

### Configuration (`component.yaml`)

- `iterations`: Iterations per seed (`1..2147483647`, default `3000`).
- `optimization`: `Ofast` (default), `O3`, or `Os` (activates Bazel feature `coremark.fast` or `coremark.size`).
- Requires `baremetal` runtime and `text_log` capability.

### Running Benchmarks on `sf32lb57-lcd`

The Clang commands require the [optional ATfE installation](getting-started.md#selecting-a-firmware-compiler) on macOS or Linux.

```sh
# SRAM CoreMark at 240 MHz HCLK
sdk.py run sf32lb57_lcd_coremark --mode sram -t gcc --port "$PORT"
sdk.py run sf32lb57_lcd_coremark --mode sram -t atfe --port "$PORT"

# NOR XIP CoreMark at 240 MHz HCLK + 96 MHz MPI2 NOR with I-cache and D-cache enabled
sdk.py flash sf32lb57_lcd_coremark -t atfe --port "$PORT"
sdk.py run sf32lb57_lcd_coremark -t atfe --port "$PORT"
```

The [CoreMark application](../examples/sf32lb57_lcd_coremark/product.yaml) uses 10,000 iterations per seed. Both modes run the 2 KiB performance (`0xe9f5`) and validation (`0x18f2`) seed sets. The firmware checks the CRCs. The host checks the HCPU clock and compares DWT timing with wall time. For XIP it also checks the NOR clock, cache and MPU state.
