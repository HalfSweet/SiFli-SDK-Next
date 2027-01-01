# Testing & Lab Automation

SiFli SDK Next provides a multi-layer testing stack spanning offline unit tests, instruction-set emulation, QEMU virtual boards, and automated hardware-in-the-loop (HIL) lab execution.

---

## Offline Verification (`sdk.py verify`)

The verification suite requires `qemu-system-arm` and runs without physical hardware. For the optional Clang run on Linux or macOS, [install ATfE](getting-started.md#selecting-a-firmware-compiler) with `./install.sh --with-atfe`. Bazel can fetch missing module dependencies on the first run.

```sh
sdk.py verify
sdk.py verify -t atfe   # Optional ATfE Clang on Linux and macOS
```

`sdk.py verify` and `sdk.py test` use the targets declared by their test suites. A developer's [local target selection](build-and-configuration.md#select-a-board-or-part) in `.sdk-target` leaves those targets unchanged. Automated tests use Bazel's own outputs and leave the [firmware published in `build/`](build-and-configuration.md#firmware-output-directory) untouched. Run native Bazel commands from the SDK root. Follow the [`.sdk/bazel-testlogs` link](build-and-configuration.md#workspace-cache-and-cleanup) to inspect individual Bazel test logs.

`sdk.py verify` executes three stages:

1. **Python Unit Tests** (`python3 -m unittest discover -s tests`):
   - [Project discovery](../tests/test_project_discovery.py) covers nested directories, `-C`, `-B`, single and multi-project commands, and standalone projects. [Firmware output tests](../tests/test_artifacts.py) check the files published for SRAM and NOR products. [Bazel target tests](../tests/test_target_bazel.py) check product isolation and Bazel's output directories for target, mode and preset combinations.
   - Configuration schemas, CEL rules, layering, `sdk.py menu`, and resource conflict checks (`test_config.py`, `test_components.py`).
   - SiliconSchema models, pinmux, errata, and PTAB v3 layout and memory lifetimes (`test_silicon.py`).
   - [Pinmux route tests](../tests/test_pinmux.py) compile valid and invalid constant calls and compare runtime combinations against SiliconSchema for each SF52 and SF57 package layout.
   - PTAB v3 defaults, overlays, validation, header macros, link windows, FTAB encoding and CLI exports (`test_ptab_*.py`, `test_validate_ptab_v3.py`, `test_region_address.py`, `test_acpu_start_alias.py` and `test_gen_ftab.py`).
   - Flash backup/verify/partial-sector preservation, UART RAM runner fault injection, BLE/CoreMark runners, and DMA probe (`test_flash.py`, `test_ram57.py`, `test_ble57.py`, `test_coremark57.py`, `test_dma_probe.py`).
   - [Installer tests](../tests/test_sdk_env.py) use small offline archives to verify [tool profiles](../tools/tools.json), the [Bazel version pin](../.bazelversion), optional ATfE installation, shared toolchain reuse, version isolation and recovery from damaged files. [Cache inspection](../tests/test_bazel_cache.py) covers Bazel's protected Linux sandbox directory and excludes symbolic links from workspace sizes.
   - [PTM compiler tests](../tests/ptmc/) (`test_ptmc.py`) compare generated words and settings with [programs written by hand](../tests/ptmc/programs.c), run both interpreters of `ptmc` against each other and compile the generated C on the host. After a deliberate change to `ptm_ins.h` or to those programs, run `python3 tests/ptmc/regen_golden.py` and review the difference.
   - [EZIP compressor tests](../tests/test_ezipc.py) read PNG and GIF files of every type, decode each stream and play each animation again, pass solid streams through zlib and check the limits of the hardware.
   - `sdk.py` extension plugins, `sdk_test` discovery/reporting and loopback `lab_agent` HTTP tests (`test_sdk_plugins.py`, `test_testcase.py`, `test_lab_agent.py`).
2. **Bazel Test Suite** (`bazel test //tests:all --test_output=errors`):
   - **Host C Unit Tests (`cc_test`)**: Compile OS-independent drivers and middleware on the host toolchain with POSIX `pthread` mutexes and hardware fakes:
     - `//tests:dma` (`//components/dma:dma_test`)
     - `//tests:logging` (`//components/log:log_test`, including compile-out checks)
     - [`//tests:runtime`](../tests/fixtures/runtime_config/) builds four images from a shared application, with default and custom [kernel headers](runtime-and-memory.md#kernel-configuration-per-image) for FreeRTOS and RTX5. It compares the idle stack size seen by the application with the linked kernel's stack symbol in each ELF. One image also replaces the header of a [component selected by label](build-and-configuration.md#headers-for-other-components).
     - `//tests:memory` (`//tests:psram_pools_test`, `//components/memory:memory_test`, `//components/mpu:mpu_test`, `//components/psram:psram_test`)
     - `//tests:spi` covers the SPI controller, master and [SF32LB57-LCD pad and chip-select cleanup](../components/boards/sf32lb57-lcd/testing/spi_test.c)
     - `//tests:uart_driver` covers the polling, DMA and async UART clients with register models for both families and an ARM firmware test
     - [`//components/ezip:info_test`](../components/ezip/info_test.c) reads the headers of images and animations that the build compresses and rejects damaged tables of frames
     - `//tests:aw9523_test`, `//tests:ble_test`, `//tests:i2c_master_test`
   - **Cross-Compile LL Header Verification (`//tests:ll_test`)**: Compiles all public `ll_*.h` headers with `-Werror` across `sf32lb52x` HCPU, `sf32lb57x` HCPU, and `sf32lb57x` LCPU platforms.
   - [`//tests:build_type_test`](../tests/build_type_test.bzl) checks the optimization level and `-g3` in firmware compile actions for each [build type](build-and-configuration.md#select-the-build-type). Add `-c dbg` to the Bazel command to run the whole suite against debug firmware. With ATfE, `//tests:products_test` and `//tests/display:display_test` need the default mode because the SRAM builds of the two LVGL examples exceed their code region in debug.
   - [`//tests:products_test`](../tests/products_test.py) checks the SF32LB57-LCD XIP defaults, addresses, lengths and checksums of the three programmed binaries. [SRAM test targets](../tests/sram/) build selected applications from the same sources and manifests in the same test run. The suite checks the bundle slots, padding, ELFs and the memory pools and display drivers linked into the QSPI and DPI applications.
   - [`//tests:ftab_test`](../tests/ftab_test.c) reads the Python-generated FTAB through the host C library, checks both active images and rejects malformed or truncated tables.
   - [SF52 PINR emulation](../tests/pinmux52_test.py) verifies package rejection, masked controller fields and wake pulls in the compiled example. The [SF57 host test](../tests/pinmux57_test.c) checks direct and matrix routing, electrical settings and pad snapshots.
   - [I²C master tests](../tests/i2c_master_test.c) check independent locks, caller-owned devices, rate selection and contention. The [SF32LB57-LCD shared bus test](../tests/sf32lb57_lcd_shared_bus_test.c) exercises the AW9523 during SHT30 conversion. [Product tests](../tests/products_test.py) verify that the linker drops unused controllers.
   - [`//tests:i2c_test`](../tests/i2c_test.py) opens all four controllers on each of SF32LB52 and SF32LB57 in Unicorn. It checks clock gates, 100 and 400 kHz timing, repeated START, NACK and timeout recovery.
   - [`//tests:nano_sht30_test`](../tests/nano_sht30_test.py) boots the same Nano application with bare metal, FreeRTOS and RTX5. Unicorn runs the firmware’s scheduler and exception handlers where applicable. The test supplies exception frames, timer ticks and sensor responses. It checks the 20 ms conversion wait, sample, CRC error, address NACK and bus shutdown. The bare-metal interrupt example also runs with a stalled controller to check the 50 ms cancellation path. Electrical timing and pull-ups require a board.
   - [`//tests:dma_hardware_test`](../tests/dma_hardware_test.py) checks DMA request routing, access grants, IRQ flags, timeouts and circular transfers. The [Nano application](../examples/nano_dma/main.c) runs concurrent copies on channels 1 and 5.
   - [`//tests:spi52_test`](../tests/spi52_test.py) exercises two SF32LB52 SPI controllers with polling, DMA, error IRQs and circular transfers. [`//tests/uart:uart_test`](../tests/uart/uart_test.py) exercises USART1–3 on both families and concurrent SF32LB52 USART3 TX and circular RX, including the final transmission-complete interrupt.
   - [`//tests:peripherals`](../tests/BUILD.bazel) combines [GPIO, timers, CRC, watchdog, eFuse, TRNG and EXTDMA](../tests/peripherals/), [advanced timers](../tests/atim/), [input capture and quadrature counting](../tests/capture/), [timer event counting](../tests/ptc/), [timekeeping](../tests/timekeeping/) and calendar validation. Peripheral test images target the [SF32LB52JUD6](../tests/fixtures/sf32lb52/product.yaml) and [SF32LB57GYD7N6](../tests/fixtures/sf32lb57/product.yaml) parts directly. Example images exercise the respective Nano and SF32LB57-LCD BSPs. The fixtures exercise the ARM register paths and selected interrupt vectors. Physical waveform timing, entropy quality, oscillator accuracy and actual resets need hardware validation.
   - The same suite covers [analog conversion](../tests/analog/), [PDM and I²S](../tests/audio/), [four simultaneous I²C buses](../tests/i2c_async/) and [SD memory](../tests/sdcard/). The [audio middleware](audio.md#verification) runs on the host with a sink and a source that the test clocks, and on both families through the [codec endpoint](../tests/audio/codec/) with modeled codec, audio processor and DMA interrupts. It injects conversion, FIFO, transaction and card failures. SD writes run against a model. The SF32LB57-LCD application reads sector zero only. Check analog calibration, microphone wiring and signal timing on hardware.
   - [`//tests:display`](display.md) covers the LVGL renderer, [display adapter](../components/lvgl_display/display_test.c), panel commands, pad restoration and the [LCDC1 registers](../components/lcdc/testing/lcdc_test.py). A [Bazel query](../tests/display/BUILD.bazel) checks the dependency boundary between LVGL and the display drivers. The [firmware tests](../tests/display/display_test.py) execute both ARM applications in Unicorn. They dispatch the LCDC1 interrupt, exercise polling fallback, check that drawing overlaps QSPI transfers and verify DPI front and back ownership. They inspect RGB565 output at three brightness levels and exercise recovery for an unknown panel, QSPI overflow and DPI underrun. The model substitutes delays and physical PSRAM probing. Panel timing, physical backlight output and bus bandwidth need hardware validation.
   - **ROM boot checks** in [`//tests:sf32lb57_lcd_boot_test`](../tests/sf32lb57_lcd_boot_test.py) compare `ftab.bin` with an independent reference digest, run the compiled BL2 through its XIP handoff, and exercise malformed descriptors and damaged applications. [`//tests/sf32lb52_lcd:boot_test`](../tests/sf32lb52_lcd/boot_test.py) starts the SF32LB52 BL2 from the clock state of the ROM, with a working and a dead crystal, and checks the clocks of the CPU and the NOR at the handoff.
   - [`//tests/storage`](../tests/storage/) cuts the power at every NOR operation of the settings store and of an update on the host. The [firmware test](../tests/storage/storage_test.py) runs BL2 and the [storage example](../examples/sf32lb57_lcd_storage/) on emulated NOR. It installs, confirms, interrupts and rolls back an update, damages both slots and rejects any NOR access while a command runs or the address alias is off.
   - **Unicorn Cortex-M33 Emulation Tests**: Execute real compiled ARM Thumb machine code in `unicorn` with synthetic peripheral models (`sf32lb57_lcd_boot_test`, `sf32lb57_lcd_dual_test`, `sf32lb57_lcd_test`, `nano_test`, `pinmux52_test`, `sf32lb57_lcd_ble_test`, `sf32lb57_lcd_gatt_test`, `sf32lb57_lcd_mpu_test`, `sf32lb57_lcd_coremark_test`).
3. **QEMU Virtual Board Smoke Tests** (`sdk.py test run --platform lab --backend qemu --tag qemu`):
   - Executes `examples/bare`, `examples/freertos`, `examples/rtx` and the three images of `examples/cpp` on `qemu-system-arm -M mps2-an505` with Arm semihosting and checks console traces and `PASS` verdicts.

---

## Continuous integration

The [CI workflow](../.github/workflows/ci.yml) runs on every pull request and on pushes to `main`. It can also be started manually. Its two jobs use Ubuntu 24.04 and need no hardware.

| Job | Checks |
| --- | --- |
| `lint` | Ruff 0.14.10 on `tools`, `tests` and `sdk.py`, and clang-format 23.1.2 on all tracked C and C++ files outside [`.clang-format-ignore`](../.clang-format-ignore) |
| `verify` | `./install.sh --profile build`, then `sdk.py verify` with GCC and QEMU |

Run the lint checks locally with the same versions.

```sh
uvx ruff@0.14.10 check tools tests sdk.py
git ls-files -z '*.c' '*.cc' '*.h' | xargs -0 uvx clang-format@23.1.2 --dry-run --Werror
```

CI covers neither ATfE nor the standalone tests below. Run `sdk.py verify -t atfe` and the relevant standalone test locally when a change affects them.

---

## Shared toolchain tests

Run the [toolchain integration test](../tests/toolchains_standalone.py) from the SDK root, separately from `sdk.py verify`. It checks that two independent application workspaces reuse the same GCC and Picolibc installations. It also exercises ATfE when installed. The test requires no board.

```sh
source ./export.sh
python3 -m unittest discover -s tests -p toolchains_standalone.py
```

## Third-party source tests

Run the [standalone integration test](../tests/sources_standalone.py) from the SDK root to check that [source selections](build-and-configuration.md#third-party-sources) coexist in one application. This test and the LVGL integration test below run separately from `sdk.py verify`. Both can fetch uncached archives and run without a board.

```sh
source ./export.sh
python3 -m unittest discover -s tests -p sources_standalone.py
```

The test builds the SF32LB57-LCD memory application with an application-supplied TLSF archive and BUILD file plus a patched local FreeRTOS checkout. It verifies both overrides in the ELF symbol table and checks that the checkout remains unchanged. The same workspace builds the RTX5, CoreMark, BLE beacon and GATT examples with SDK releases.

## LVGL configuration tests

The `//tests:display` suite includes [`//tests/fixtures/lvgl:config_test`](../tests/fixtures/lvgl/). It builds two images in one bundle from the same application and checks that their different LVGL memory pool sizes match each image's `lv_conf.h`.

Run the [LVGL integration test](../tests/lvgl_standalone.py) separately from `sdk.py verify` to exercise [source and header selection](display.md#configure-lvgl) in a standalone Bazel workspace.

```sh
source ./export.sh
python3 -m unittest discover -s tests -p lvgl_standalone.py
```

The test builds the SF32LB57-LCD QSPI application with the SDK and application headers and checks the selected version, memory pools and fonts. It exercises both SDK releases and a fork supplied as a local archive and a checkout. It verifies custom BUILD files, patch application, rebuilds after edits and preservation of the checkout. Invalid selections, digests and paths must fail.

## Automated Test Runner (`sdk.py test`)

`tools/sdk_test` provides a Twister-aligned test discovery, planning, execution, and reporting framework supporting both virtual QEMU runs and real-hardware HIL benches.

### Core Commands

```sh
# List available harnesses and backends
sdk.py test info

# Discover testcase.yaml suites (default root: examples/)
sdk.py test list
sdk.py test list --tag hardware --json

# Inspect execution plan and check fixture compatibility
sdk.py test plan -p lab
sdk.py test plan -p sf32lb57-lcd --agent-url http://127.0.0.1:8760 --check-fixtures

# Execute suites on QEMU or a Lab Agent hardware bench
sdk.py test run -p lab --backend qemu --tag qemu
sdk.py test run -p sf32lb57-lcd -t sf32lb57_lcd.coremark.xip --agent-url http://127.0.0.1:8760 --junit report.xml

# Inspect fixture catalog, validate bench bindings, and validate test parameters
sdk.py test fixtures types
sdk.py test fixtures list --agent-url http://127.0.0.1:8760
sdk.py test binding check --file tools/lab_agent/examples/sf32lb57-lcd.yaml
sdk.py test params check -T examples
```

### `testcase.yaml` Capabilities (`tools/sdk_test/schema/testcase.schema.json`)

Each test suite is declared in `testcase.yaml` (Draft 2020-12 JSON Schema):

- **Selection & Filtering**: `platform_allow`, `platform_exclude`, `integration_platforms`, `depends_on` (matched against the combined SoC and board capabilities, including those of a [project board](build-and-configuration.md#authoring-a-project-board)), `tags`, `timeout`, `build_only`, `skip`.
- **Single-DUT and Multi-DUT**: Supports single-DUT tests as well as multi-DUT `dut:` role definitions (`1..2` roles with per-role `project_dir`, `start_order`, `platform_sets`, and named secondary `consoles`).
- **Harnesses**:
  - **`console`**: Ordered or unordered single-line / multi-line regex matching over captured output (`examples/{bare,cpp,freertos,rtx}/testcase.yaml`).
  - **`unity`**: Parses ThrowTheSwitch Unity test summaries in either passive `autorun` mode or interactive prompt/command mode.
  - **`pytest`**: Runs a `pytest` suite (`examples/sf32lb57_lcd_coremark/pytest/test_coremark.py`) with auto-loaded `sdk_test.pytest_plugin` providing session fixtures: `dut` (or `DutGroup`), `console`, `params`, `task_context`, `lvgl`, host instruments (`usb_host`, `ppk2`, `logic_analyzer`), and wireless peers (`bt_peer`, `wifi_peer`).
- **Suite Helpers (`tools/sdk_test/suite_helpers/`)**: Ready-made helpers for `lvgl` (input injection, widget-tree inspection, RGB565 PackBits snapshot capture and image comparison), `cherryusb` (`lsusb`), and `sifli_app` BLE testing.
- **Parameters & Secrets (`params.py`)**: Resolves parameters across `--param KEY=VALUE` > `SIFLI_TEST_PARAM_*` env > params YAML (`--params-file` / `~/.sifli/test-params.yaml`) > testcase defaults, passes data via short-lived files, redacts secrets (`***`) from logs/reports, and blocks secret transmission to non-loopback agents unless explicitly allowed.
- **Reports (`report.py`)**: Generates per-test logs (`build.log`, `device.log`, `runner.log`, `burn.log`, per-fixture/per-console logs), structured JSON summaries, and JUnit XML (`--junit`).
- **ELF Symbol Introspection (`symbols.py`)**: Lazy `pyelftools` lookup of ELF symbol addresses and DWARF struct member offsets.

---

## Lab Agent Server (`sdk.py lab-agent`)

`tools/lab_agent` exposes physical development boards and laboratory instruments over an HTTP control plane (Protocol `4`, default `http://127.0.0.1:8760`).

### Starting a Local Lab Agent

See [`tools/lab_agent/examples/sf32lb57-lcd.yaml`](../tools/lab_agent/examples/sf32lb57-lcd.yaml) for a starter bench configuration:

```sh
# Validate bench configuration and serial/tool paths
sdk.py lab-agent -c tools/lab_agent/examples/sf32lb57-lcd.yaml --check

# List configured testbeds and fixtures
sdk.py lab-agent -c tools/lab_agent/examples/sf32lb57-lcd.yaml --list

# Serve the bench over HTTP
sdk.py lab-agent -c tools/lab_agent/examples/sf32lb57-lcd.yaml --host 127.0.0.1 --port 8760
```

### Supported Transports & Controls

- **Flashing Transports**:
  - `sftool`: Programs NOR via `sftool_param.json` over UART and verifies each image. For SF32LB57 firmware the agent checks the chip ID first.
  - `jlink`: Drives `JLinkExe` / `JLink.exe` SWD programming (`download.jlink`), reset, and memory reads.
  - `uartburn`: Drives `ImgDownUart.exe` (`downfile.ini`).
- **Reset & Power Controls**: `rts`, `sftool`, `jlink`, `auto`, `manual`, and serial multi-channel relay `switch` (reset and wake).
- **Consoles & Allocation**: Exclusive testbed and multi-DUT group allocation (`/allocate`, `/release`), digest-keyed bounded firmware cache, cursor-polled main/secondary/fixture console streams, and loopback debug leases (`/debug/*`).

---

## Fixtures & Laboratory Instruments

Fixtures are declared in `tools/sdk_test/fixture_types.yaml` and referenced in `testcase.yaml` using `name`, `name:cap1,cap2`, or `name@instance:cap`:

| Fixture | Capabilities / Controls | Notes |
| --- | --- | --- |
| **`bt_peer`** | `ble`, `classic` | Peer-protocol wireless instrument supporting BLE scan/connect/PHY/MTU/advertising/periodic-adv/GATT/bonding and Bluetooth Classic inquiry/pairing/SPP (`tools/sdk_test/instruments/bt_peer.py`, `classic.py`) |
| **`wifi_peer`** | `ap` | SoftAP control instrument with hex-framed SSID/key commands (`wifi_peer.py`) |
| **`wifi_ap`** | `2g`, `5g` | Parameterized AP fixture (`ssid`, `security: open\|wpa2\|wpa3`, secret `psk`) |
| **`logic_analyzer`** | Digital capture & protocol decode | Driven via `sigrok-cli` (e.g., `kingst-la2016`, up to 48 MHz, edge/level triggers); pure-Python `.npz` frequency/duty-cycle analysis (`tools/la_analysis`) and `.kvdat` / PulseView `.sr` export |
| **`ppk2`** | Power supply & 100 kS/s current + 8-ch logic | Pure-Python Nordic PPK2 serial driver (800–5000 mV source meter, ramp-down, calibration, spike filtering, port arbitration) with `.ppk2` archive export |
| **`usb_host`** | USB enumeration, CDC serial, HID, audio, MSC | Windows `ctypes` (`SetupAPI`/`CfgMgr32`/`hid.dll`) host observation, exclusive CDC byte-stream sessions, and traversal-safe read-only MSC volume inspection |
| **`spi_nor_flash`**, **`spi_nand_flash`**, **`i2c_sensor`** | Passive bus attachments | Lab wiring is recorded in the hardware map (`binding.py`). Firmware configures its pads separately through [Pinmux](pinmux.md). |
