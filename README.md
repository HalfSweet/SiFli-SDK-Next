# SiFli SDK Next

[English](README.md) | [简体中文](README_CN.md)

**SiFli SDK Next** is a modular embedded firmware SDK for SiFli Arm Cortex-M33 SoCs, engineered around **Bazel (Bzlmod)** and an **Everything is a Component** architecture.

Choose a part number or a board in `product.yaml`. Add the drivers and board support libraries you need in `BUILD.bazel`, then open devices from C. The SDK supports both standalone applications and multi-image products with shared memory, a bootloader, or a Bluetooth LE controller.

## Key Capabilities

- **Compose SDK and application-local components** as ordinary Bazel libraries. Optional `component.yaml` contracts define Draft 2020-12 JSON Schemas, CEL derived values and assertions, feature flags, and resource claims. The build checks declared claims across images. Applications manage peripherals opened directly from C.
- **Build multi-core firmware with Bazel**. Bzlmod and Starlark transitions give each image its own target platform, ABI, runtime and generated linker script. OpenSiFli Arm GCC 14.2.1 and the optional Arm Toolchain for Embedded (ATfE) Clang 23.1.0 share an Arm sysroot that defaults to Picolibc 1.8.12.
- **[Choose third-party dependencies](docs/build-and-configuration.md#third-party-sources)** in the application's `MODULE.bazel`. Select an SDK release, a checksum-pinned archive or a local directory for CMSIS, FreeRTOS, RTX5, TLSF, CoreMark, SiFli-Bluetooth, LVGL or the Picolibc sysroot. Each selection applies to all images. See the [FreeRTOS example](examples/freertos/deps.MODULE.bazel).
- **Select a runtime per image**. FreeRTOS (default), CMSIS-RTX5 and bare-metal execution share the same API (`sf_entry`, `sf_runtime_start`, `sf_sleep_ms`, `sf_mutex_t`). Both kernels isolate Picolibc thread-local storage (TLS) per thread.
- **Silicon-Validated Hardware Abstraction**:
  - Machine-readable SoC metadata via **SiliconSchema** (pinmux, memory maps, SiP flash/PSRAM, package pinouts).
  - Configure pad functions and electrical settings from C with [Pinmux](docs/pinmux.md). The selected part determines which pads are available.
  - Zero-overhead `static inline` register access via **SiFli LL** (`SF32LB52`, `SF32LB57` and `SF32LB58`).
  - Independent **I²C1–4** buses on the SF32LB52, SF32LB57 and SF32LB58 HCPU support polling and cancellable interrupt transfers. The **SHT30** sensor and **AW9523** expander drivers use an open bus handle and a 7-bit address. Each device can inherit the bus speed or select 100 or 400 kHz.
  - **SPI1–2** and **USART1–3** support polling, blocking DMA TX, one-shot asynchronous transfers and circular DMA. The SF32LB52/SF32LB58 DMAC1 and SF32LB57 GPDMA1 provide eight channels each.
  - **GPIO1** inputs, push-pull outputs and edge interrupts. [Other HCPU peripherals](docs/peripherals.md) include timers, PWM, input capture, [quadrature encoders](docs/capture.md#quadrature-encoders), RTC, the watchdog, hardware CRC, chip ID and hardware random bytes.
  - [Analog sampling](docs/analog.md) covers GPADC and die temperature. [Digital audio](docs/audio.md) supports PDM and I²S. [SD memory](docs/peripherals.md#sd-memory-cards) supports sector reads and writes over one or four data lines.
  - **[Programmable I/O](docs/ptm.md)** on the four PTM1 cores of SF32LB57, with a compiler for the PTM language, an assembler and FIFO access through DMA.
  - **[Compressed images](docs/ezip.md)** for the EZIP decoder of SF32LB52, SF32LB57 and SF32LB58. The build compresses PNG files and animations from GIF or APNG files. The decoder unpacks an image or a frame to memory while the CPU sleeps.
  - **[Display and LVGL](docs/display.md)** use a common pixel interface for asynchronous QSPI transfers and DPI frame swaps. Both SF32LB57-LCD examples use double buffering. The drivers and LVGL also work independently. Each image can [supply its own `lv_conf.h`](docs/display.md#configure-lvgl) for the selected LVGL source.
- **Memory, Cache, and External PSRAM Management**: Multi-pool **TLSF** dynamic memory allocator with capability-based and DMA-master-aware allocation, libc (`malloc`/`free`/`aligned_alloc`) interposition, a [default heap](docs/runtime-and-memory.md#default-heap) in the SRAM that an application leaves free, Armv8-M **MPU** and L1 cache policy validation, and **MPI1 PSRAM** initialization (HyperBus or Xccela) at 144 MHz.
- **Dual-Core Bluetooth LE**: Build and embed LCPU Bluetooth controller ROM extensions inside HCPU NOR applications with RF calibration, hardware patch tables, IPC H4 HCI transport, a freestanding BLE beacon/scanner, and a full **Zephyr BLE Host** (GAP/GATT/ATT/L2CAP) running statically on FreeRTOS.
- **Partitioned NOR Flash Boot & Programming**: Declarative `ptab v3` partition tables, binary `ftab.bin` generation, SRAM-to-XIP second-stage bootloader (BL2) for NOR on MPI2 (96 MHz) or MPI3 (72 MHz), sparse `flash.json` manifests, verified `sftool` programming with optional backup/readback, and volatile SRAM execution over UART debug.
- **End-to-End Automated Verification**: Host C unit tests with hardware mocks, Python validation tests, Unicorn Cortex-M33 binary emulation tests, QEMU virtual board execution, and an extensible **Lab Agent** hardware-in-the-loop (HIL) test framework supporting `console`, `unity`, and `pytest` harnesses plus logic analyzer, PPK2 power profiler, USB host, and wireless peer instruments.

## Supported Targets & Runtimes

For a board-free SRAM image, set `part: sf32lb57gyd7n6` as in [minimal](examples/minimal/product.yaml), or use another supported SF32LB52, SF32LB57 or SF32LB58 part. For a named target, set `board: sf32lb57-lcd`, `board: sf32lb58-core`, `board: sf32lb52-lcd`, `board: mosaico`, `board: nano`, or `board: lab`. Choose exactly one of `part` and `board`.

Each board keeps its [profile](components/boards/sf32lb57-lcd/board.yaml) and [BSP libraries](components/boards/sf32lb57-lcd/BUILD.bazel) in `components/boards/<board>/`. A project can describe [its own board](docs/build-and-configuration.md#authoring-a-project-board) in the same directory layout. Selecting a profile supplies build settings and leaves peripherals unopened. SF32LB57-LCD applications can link separate Bazel targets for I²C, RGB, external SPI, the digital microphone, SD cards, displays, PSRAM setup or the console. The BSP or application selects the wiring in C. See [Hardware & Silicon](docs/hardware-and-silicon.md) for handle ownership and wiring.

| Board | SoC / Part | Cores & ABI | Supported Runtimes | Highlights |
| --- | --- | --- | --- | --- |
| **`sf32lb57-lcd`** (`SF32LB57-DevKit-LCD`) | `SF32LB57` (`SF32LB57GYD7N6`, N16R16) | HCPU (`aapcs_vfp`), LCPU (`aapcs_soft`) | HCPU: FreeRTOS, bare-metal, RTX5<br>LCPU: bare-metal | 16 MiB MPI2 NOR XIP, 16 MiB MPI1 PSRAM, 12–240 MHz HCLK, dual-core BLE, GPDMA1, SPI1, I²C1, USART1, AW9523 RGB LED |
| **`sf32lb58-core`** (`SF32LB58-DevKit-Core`) | `SF32LB58` (`SF32LB586VDD36`) | HCPU (`aapcs_vfp`), LCPU (`aapcs_soft`) | HCPU: FreeRTOS, bare-metal, RTX5<br>LCPU: bare-metal | Dual 16 MiB MPI1/MPI2 x16 HPI PSRAM, 12–240 MHz HCLK, C-Bus ITCM, DMAC1, EXTDMA, USART1, I²C4 |
| **`mosaico`** (Mosaico core board) | `SF32LB57` (`SF32LB57EYBBN6`) | HCPU (`aapcs_vfp`) | FreeRTOS, bare-metal, RTX5 | 16 MiB MPI3 NOR XIP, 12–240 MHz HCLK, 480 × 480 CO5300 panel, I²C2, USART1, TCA9555 power control |
| **`sf32lb52-lcd`** (`SF32LB52-DevKit-LCD`) | `SF32LB52` (`SF32LB525UC6`, N16R8) | HCPU (`aapcs_vfp`) | FreeRTOS, bare-metal, RTX5 | 16 MiB MPI2 NOR XIP, 12–240 MHz HCLK, USART1 console |
| **`nano`** (`SF32LB52-DevKit-Nano`) | `SF32LB52` (`SF32LB52JUD6`) | HCPU (`aapcs_vfp`) | bare-metal, FreeRTOS, RTX5 | HP SRAM execution, GPIO1 outputs or I²C1 on `PA41` and `PA42` |
| **`lab`** (Virtual QEMU) | Arm MPS2-AN505 (`mps2_an505`) | `main` (`aapcs_vfp`) | FreeRTOS, bare-metal, RTX5 | Offline Cortex-M33 execution via `qemu-system-arm` with Arm semihosting |

## Quick Start

### Prerequisites

- Git and [uv](https://docs.astral.sh/uv/getting-started/installation/) on `PATH`
- A host C/C++ compiler (e.g. Xcode Command Line Tools on macOS, GCC/Clang on Linux, MSVC on Windows) for host unit tests
- Optional: `qemu-system-arm` for virtual board execution and `sdk.py verify`

### 1. Install and Activate the Environment

Run the installer from the SDK root. It prepares Python 3.14 and initializes the SiliconSchema submodule. The [default profile](tools/tools.json) installs Bazel, `sftool`, Arm GCC and Picolibc. The SDK reads the Bazel version from [`.bazelversion`](.bazelversion). Activate the environment in each terminal session.

```sh
./install.sh
source ./export.sh
```

On Windows, run the PowerShell scripts.

```powershell
.\install.ps1
. .\export.ps1
```

SDK examples and standalone projects share the [installed toolchains](docs/getting-started.md#what-the-installer-manages) under `~/.sifli/next/toolchains/`. On macOS and Linux, run `./install.sh --with-atfe` to add Clang alongside GCC. Check the installation offline with `./install.sh --check`, adding `--with-atfe` to include Clang.

For China mirrors, set `SIFLI_SDK_MIRROR_CHINA=1` before installation. See [Getting Started](docs/getting-started.md#installer-profiles-mirrors-and-offline-mode) for custom locations, mirrors and offline installation.

### 2. Inspect, Configure, Build, and Run

Inside an example or standalone project, run `sdk.py build` from the project directory or any subdirectory. The CLI finds the nearest `product.yaml` and writes the final firmware files to `build/` beside it. Try the [minimal example](examples/minimal/) on several targets without editing its manifest.

```sh
cd examples/minimal
sdk.py build
sdk.py set-target nano
sdk.py build                                              # Nano ELF at build/firmware_app.elf
sdk.py -B build/sf32lb57-lcd build --target sf32lb57-lcd  # SF32LB57-LCD XIP files, including ftab.bin
sdk.py plan --target SF32LB52JUD6                         # Preview an exact part
sdk.py set-target --reset                                 # Restore the product.yaml default
cd ../..
```

From the SDK root, `sdk.py build minimal` and `sdk.py -C examples/minimal build` both write to `examples/minimal/build/`. To [choose another output directory](docs/build-and-configuration.md#firmware-output-directory), put `-B PATH` or `--build-dir PATH` before the command. See [Project and target selection](docs/build-and-configuration.md#project-and-target-selection) for target precedence and compatibility.

SF32LB57-LCD, SF32LB52-LCD and Mosaico applications default to executing in place (XIP) from NOR flash. Use `--mode sram` to build a temporary SRAM image for debugging. Nano, the virtual lab board and part-only projects default to SRAM. See [boot modes](docs/build-and-configuration.md#select-the-boot-mode). Every build optimizes for size unless you select the debug [build type](docs/build-and-configuration.md#select-the-build-type).

```sh
cd examples/sf32lb57_lcd_lvgl
sdk.py build                            # app.bin, bootloader.bin, ftab.bin and flash.json in build/
sdk.py -B build/sram build --mode sram  # Keep the SRAM build separately
sdk.py -B build/debug build --build-type debug  # Compile with -Og for easier stepping
sdk.py flash --dry-run                  # Verify the default XIP files offline
sdk.py cache info                       # Inspect workspace and download cache usage
cd ../..
```

Bazel keeps intermediate files such as `.o` files in `.sdk/bazel/` at the workspace root containing `MODULE.bazel`. SDK examples share this directory. Each standalone project has its own. Inside a project, `sdk.py clean` removes its published firmware. [`sdk.py fullclean`](docs/build-and-configuration.md#workspace-cache-and-cleanup) also clears Bazel state for the **whole workspace**. Both commands preserve the shared toolchains and download caches.

```sh
# Inspect a resolved multi-core product plan
sdk.py plan dual

# Build a board-free SRAM image with the standard application entry
sdk.py build minimal

# Build the same Nano SHT30 application with each runtime
sdk.py build nano_sht30 --preset baremetal
sdk.py build nano_sht30 --preset freertos
sdk.py build nano_sht30 --preset rtx5

# Preview or interactively edit component configuration
sdk.py menu bare --set app.pulse.spare.enabled=true
sdk.py menu bare --edit

# Build a NOR XIP Bluetooth GATT peripheral with GCC or the optional ATfE compiler
sdk.py build sf32lb57_lcd_gatt
sdk.py build sf32lb57_lcd_gatt -t atfe

# Run a FreeRTOS application on the virtual MPS2-AN505 board in QEMU
sdk.py run freertos

# Run the full offline verification suite (unit tests, Bazel tests, QEMU tests)
sdk.py verify
```

For [Nano with an SHT30](docs/hardware-and-silicon.md#nano-sht30), connect SCL to PA41 and SDA to PA42. Load `examples/nano_sht30/build/firmware_app.elf` into SRAM with a debugger. When `sf_exit_status` is zero, inspect `sample`. This example needs no console.

### 3. Run or Flash on SF32LB57-DevKit-LCD Hardware

The SF32LB57-LCD SRAM command requires an image with the UART runner protocol. The `:runner` library handles the console handshake, and `:blink_runner` adds RGB support. Board-free images use an external SRAM loader.

```sh
export PORT=/dev/cu.wchusbserialXXXXXXXX

# Verify UART debug connectivity
sdk.py probe --port "$PORT"

# Execute an application in internal SRAM without modifying NOR flash
sdk.py run sf32lb57_lcd --mode sram --port "$PORT"

# Inspect and program a NOR XIP product (ftab.bin + bootloader.bin + app.bin)
sdk.py flash sf32lb57_lcd_gatt --dry-run
sdk.py flash sf32lb57_lcd_gatt --port "$PORT"
sdk.py run sf32lb57_lcd_gatt --port "$PORT"

# Program an application and show its console
sdk.py flash hello --port "$PORT" --monitor
sdk.py monitor hello --port "$PORT"
```

### 4. Create a Standalone Project

Use `--part` to start a minimal SRAM application or `--example` to copy a product from the [example catalog](#example-catalog). With neither option, `sdk.py init` defaults to `freertos` on the virtual `lab` board.

```sh
# Create and run the default project in QEMU
sdk.py init ../my_project
cd ../my_project
sdk.py run
sdk.py run --preset debug
sdk.py build --preset release

# Start with the minimal template for a specific part
sdk.py init ../my_chip --part SF32LB52JUD6
sdk.py build ../my_chip

# Explore a project-local component
sdk.py init ../my_instrument --example gate

# Use the SDK's SHT30 driver on SF32LB57-LCD
sdk.py init ../my_sensor --example sf32lb57_lcd_sht30
sdk.py build ../my_sensor

# Build a dual-core GATT peripheral for SF32LB57-DevKit-LCD
sdk.py init ../my_gatt --example sf32lb57_lcd_gatt
sdk.py build ../my_gatt
```

Edit `main.c` and `product.yaml` in the new project. It has its own Bzlmod workspace, with a relative `local_path_override` pointing to this SDK checkout. Use `sdk.py build` to apply the local selection in `.sdk-target`. Running `bazel build //:firmware` from the workspace root uses the default in `product.yaml`.

## Example Catalog

| Example | Target | Runtime | Capability Demonstrated |
| --- | --- | --- | --- |
| [`bare`](examples/bare/) | `lab` | bare-metal | Minimal QEMU pulse application with a disabled spare output |
| [`cpp`](examples/cpp/) | `lab` | bare-metal, FreeRTOS, CMSIS-RTX5 | C++ constructors, heap objects and a semaphore given by a timer interrupt |
| [`freertos`](examples/freertos/) | `lab` | FreeRTOS | Two pulse instances and project-local [debug and release presets](examples/freertos/configs/) |
| [`gate`](examples/gate/) | `lab` | FreeRTOS | Application-local component with logical output claims and generated C bindings |
| [`hello`](examples/hello/) | `sf32lb57-lcd`, `sf32lb52-lcd`, `mosaico`, `nano` | FreeRTOS | Logs, `printf` and the default heap on the optional [UART console](docs/logging.md#uart-console) |
| [`ezip`](examples/ezip/) | `sf32lb57-lcd`, `sf32lb52-lcd`, `mosaico`, `nano` | FreeRTOS | Decode [compressed images](docs/ezip.md), an area of one and an animation, blocking and in the background |
| [`rtx`](examples/rtx/) | `lab` | CMSIS-RTX5 | CMSIS-RTOS2 RTX5 runtime adapter |
| [`nano`](examples/nano/) | `nano` | bare-metal | SF32LB52 SRAM application driving `PA41` |
| [`nano_analog`](examples/nano_analog/) | `nano` | bare-metal | Read the raw battery monitor code and die temperature without external wiring |
| [`nano_dma`](examples/nano_dma/) | `nano` | bare-metal | Concurrent polled and interrupt-driven SRAM copies with data and interrupt checks |
| [`nano_extdma`](examples/nano_extdma/) | `nano` | bare-metal | Fill SRAM with a word pattern and check an asynchronous EXTDMA copy |
| [`nano_i2c_async`](examples/nano_i2c_async/) | `nano` | bare-metal | Measure an SHT30 over interrupt-driven I²C1 with a cancellation deadline |
| [`nano_identity`](examples/nano_identity/) | `nano` | bare-metal | Read the 16-byte factory ID and generate a random sample in SRAM |
| [`nano_pwm`](examples/nano_pwm/) | `nano` | bare-metal | GPTIM1 on PA41 at 1 kHz, switching duty from 25% to 75% |
| [`nano_sht30`](examples/nano_sht30/) | `nano` | bare-metal, FreeRTOS, RTX5 | Read an external SHT30 on I²C1 and inspect the result in a debugger |
| [`nano_timekeeping`](examples/nano_timekeeping/) | `nano` | bare-metal | Compare LPTIM1 ticks with BTIM2 and read the RTC without changing it |
| [`light_sleep`](examples/light_sleep/) | `sf32lb57-lcd` | bare-metal | Measure LPCLK, then enter [light sleep](docs/power.md) for 500 ms and wake from LPTIM1 |
| [`minimal`](examples/minimal/) | `sf32lb57gyd7n6` | bare-metal | Board-free SRAM startup with `app_entry` and `sf_app_main()` |
| [`direct`](examples/direct/) | `sf32lb52jud6` | bare-metal | Board-free SRAM startup with a custom entry that routes GPIO1 to `PA41` |
| [`pinmux52`](examples/pinmux52/) | `sf32lb52jud6` | bare-metal | Route I²C1 SCL to `PA41` and choose SDA at runtime (default `PA42`) |
| [`dual`](examples/dual/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | Standalone dual-core HCPU + LCPU SRAM bundle |
| [`sf32lb57_lcd`](examples/sf32lb57_lcd/) | `sf32lb57-lcd` | FreeRTOS | AW9523 RGB LED pulsing with hardware readback |
| [`sf32lb57_lcd_audio`](examples/sf32lb57_lcd_audio/) | `sf32lb57-lcd` | bare-metal | Record 100 ms on the digital PDM microphone option and report the peak level |
| [`sf32lb57_lcd_drivers`](examples/sf32lb57_lcd_drivers/) | `sf32lb57-lcd` | FreeRTOS | Concurrent tasks sharing UART and I²C peripheral handles |
| [`sf32lb57_lcd_rgb`](examples/sf32lb57_lcd_rgb/) | `sf32lb57-lcd` | bare-metal | Open I²C and RGB directly, light green for 500 ms, restore and close without a UART runner |
| [`sf32lb57_lcd_sdcard`](examples/sf32lb57_lcd_sdcard/) | `sf32lb57-lcd` | bare-metal | Report SD card capacity and a checksum of the first sector without writing to the card |
| [`sf32lb57_lcd_sht30`](examples/sf32lb57_lcd_sht30/) | `sf32lb57-lcd` | bare-metal | Read an external SHT30 on I²C1 and print temperature and humidity over UART |
| [`sf32lb57_lcd_libc`](examples/sf32lb57_lcd_libc/) | `sf32lb57-lcd` | FreeRTOS / RTX5 / bare-metal | Picolibc standard library and per-thread TLS `errno` isolation |
| [`sf32lb57_lcd_lvgl`](examples/sf32lb57_lcd_lvgl/) | `sf32lb57-lcd` | bare-metal | 390 × 450 CO5300 QSPI, two SRAM strips for overlapping transfer and rendering, SDK default LVGL configuration |
| [`sf32lb57_lcd_lvgl_dpi`](examples/sf32lb57_lcd_lvgl_dpi/) | `sf32lb57-lcd` | bare-metal | 1024 × 600 HTM-H070A20 A01, two PSRAM frames, PWM backlight and a [project `lv_conf.h`](examples/sf32lb57_lcd_lvgl_dpi/config/lv_conf.h) |
| [`mosaico_lvgl`](examples/mosaico_lvgl/) | `mosaico` | FreeRTOS | LVGL animations on the 480 × 480 CO5300 panel at 240 MHz |
| [`sf32lb57_lcd_memory`](examples/sf32lb57_lcd_memory/) | `sf32lb57-lcd` | FreeRTOS | TLSF heap, libc interposition, and aligned GPDMA1 SRAM copies |
| [`sf32lb57_lcd_psram`](examples/sf32lb57_lcd_psram/) | `sf32lb57-lcd` | FreeRTOS | 16 MiB MPI1 PSRAM, MPU/D-cache policy, multi-pool TLSF, and DMA grants |
| [`sf32lb57_lcd_dma`](examples/sf32lb57_lcd_dma/) | `sf32lb57-lcd` | FreeRTOS | GPDMA1 channel pool, concurrent copies, unaligned and async IRQ transfers |
| [`sf32lb57_lcd_ptm`](examples/sf32lb57_lcd_ptm/) | `sf32lb57-lcd` | FreeRTOS | [PTM1 programs](docs/ptm.md) in the PTM language, assembler and C macros, with several cores, FIFOs and DMA |
| [`sf32lb57_lcd_spi`](examples/sf32lb57_lcd_spi/) | `sf32lb57-lcd` | FreeRTOS | SPI1 loopback in modes 0–3 with polling and DMA, using internal loopback or optional external wiring |
| [`sf32lb57_lcd_async`](examples/sf32lb57_lcd_async/) | `sf32lb57-lcd` | FreeRTOS | Interrupt-driven one-shot and circular DMA for SPI1 and USART1 |
| [`sf32lb57_lcd_coremark`](examples/sf32lb57_lcd_coremark/) | `sf32lb57-lcd` | bare-metal | CoreMark at 240 MHz HCLK with NOR XIP or `--mode sram` |
| [`sf32lb57_lcd_flash`](examples/sf32lb57_lcd_flash/) | `sf32lb57-lcd` | FreeRTOS | Project PTAB overlay customizing the RAM layout of a NOR XIP application |
| [`sf32lb57_lcd_storage`](examples/sf32lb57_lcd_storage/) | `sf32lb57-lcd` | bare-metal | Settings, a littlefs file and an A/B update on the boot NOR |
| [`sf32lb57_lcd_ble`](examples/sf32lb57_lcd_ble/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | Dual-core BLE beacon and scanner with embedded LCPU controller |
| [`sf32lb57_lcd_gatt`](examples/sf32lb57_lcd_gatt/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | Zephyr BLE Host GATT peripheral (Nordic UART Service echo) on FreeRTOS |

## Documentation

| Guide | Description |
| --- | --- |
| [Getting Started](docs/getting-started.md) | Environment setup, tool profiles, mirrors, offline installs, compilers, and project scaffolding |
| [Architecture](docs/architecture.md) | Component philosophy, multi-image Bazel build pipeline, and boot-to-application lifecycle |
| [Build & Configuration](docs/build-and-configuration.md) | `product.yaml`, `component.yaml`, JSON Schema/CEL rules, `sdk.py menu`, Bazel rules, and CLI plugins |
| [Hardware & Silicon](docs/hardware-and-silicon.md) | Supported boards, SiliconSchema database, LL register headers, CMSIS, BSP contract, and clocking |
| [Pinmux](docs/pinmux.md) | Pad and signal selection in C, electrical settings, package checks and restoring pad state |
| [Runtime & Memory](docs/runtime-and-memory.md) | Cortex-M33 startup, Picolibc TLS, FreeRTOS/RTX5/bare-metal runtimes, MPU, PSRAM, and TLSF heap |
| [Peripheral Drivers](docs/drivers.md) | Driver framework, DMA, I²C, SPI, UART (polling/async/circular), GPIO, SHT30, AW9523, and Pulse |
| [Clocks](docs/clock.md) | Reading clocks, changing HCLK at run time, following a change in a driver and sharing DLL2 |
| [Low Power](docs/power.md) | Light sleep, wake sources, clock holds and board qualification |
| [HCPU Peripherals](docs/peripherals.md) | Family coverage, analog sampling, timekeeping, digital audio and SD memory |
| [EZIP images](docs/ezip.md) | PNG and GIF compression, animations, decoder API, image formats and limits of the hardware |
| [Display and LVGL](docs/display.md) | LCD controller, panel drivers, buffer ownership and LVGL examples |
| [Logging](docs/logging.md) | Severity levels, per-tag filters, the optional UART console, custom sinks, compile-time stripping, and printf format subset |
| [Bluetooth LE](docs/bluetooth.md) | Dual-core LCPU controller embedding, RF calibration, IPC H4 HCI, BLE beacon, and Zephyr GATT Host |
| [Storage and Updates](docs/storage.md) | NOR partitions, power-fail safe settings, littlefs and A/B updates with rollback |
| [Flash, Boot & Benchmarking](docs/flash-and-boot.md) | `ptab v3`, `ftab.bin`, BL2 bootloader, `sftool` programming, RAM runner, and CoreMark |
| [Flash Stub](docs/flash-stub.md) | SRAM program and UART protocol for fast NOR programming |
| [Testing & Lab Automation](docs/testing.md) | Host unit tests, Unicorn emulation, QEMU, `sdk.py test`, and `sdk.py lab-agent` HIL testing |
| [Component Catalog](docs/components.md) | Reference index of every component, target, contract, and platform constraint |
| [Contributing](CONTRIBUTING.md) | Development workflow, coding style, formatting, Conventional Commits, and PR checklist |
| [Agent Guidelines](AGENTS.md) | Engineering rules and repository reference for AI coding agents |

## License

SiFli SDK Next is licensed under the [Apache License 2.0](LICENSE). Third-party components retain their respective licenses (such as [TLSF](components/memory/LICENSE.tlsf) and upstream Bzlmod dependencies declared in [`MODULE.bazel`](MODULE.bazel)).
