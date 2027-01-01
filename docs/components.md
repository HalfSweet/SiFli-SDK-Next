# Component Catalog

Every capability in **SiFli SDK Next** is organized as a component under [`components/`](../components/). This reference catalogs all built-in components by architectural layer, listing their Bazel targets, configuration contracts, platform constraints, and responsibilities.

The versions below are SDK defaults. The [third-party source table](build-and-configuration.md#available-dependencies) links each selectable dependency to its extension, BUILD targets and standalone example. Applications can supply a release, archive or local checkout for each dependency while keeping the SDK targets listed here.

Firmware components use the [installed Arm toolchain](getting-started.md#selecting-a-firmware-compiler). GCC and optional ATfE Clang share the [Picolibc sysroot](runtime-and-memory.md#picolibc--thread-local-storage-tls). Host tests use the host C/C++ compiler.

---

## Silicon Schema & Low-Level Layer

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`arch`](../components/arch/) | `:processor`, `:abi`, `//components/arch/arm:cortex_m33_base` | — | Armv8-M | Processor and ABI constraints for platform and toolchain selection. |
| [`soc`](../components/soc/) | `:soc`, `:core`, `:hcpu`, `:lcpu`, `:main` | `<soc>/platform.yaml` | `sf32lb52x`, `sf32lb57x`, `mps2_an505` | Shared core roles, SoC constraints, supported silicon models, runtimes, memory reservations, handoff clocks and resource bindings. |
| [`silicon_schema`](../components/silicon_schema/) | `:SF32LB52x`, `:SF32LB52_X`, `:SF32LB56x`, `:SF32LB57x`, `:SF32LB58x` | — | Host / Build | Machine-readable chip databases (`upstream/` + `errata/`), pinmux/PINR/matrix expansion, memory & SiP flash/PSRAM schema validation (`model.py`). |
| [`pinmux`](../components/pinmux/) | `:pinmux`, `:host57` | C API | SF32LB52x and SF32LB57x HCPU products, SF32LB56x and SF32LB58x backend sources, SF57 host adapter | [Configure pad functions and electrical settings](pinmux.md), check package availability and save or restore one pad. SiliconSchema supplies route data. |
| [`cmsis`](../components/cmsis/) | `:cmsis` | — | `cortex_m33` | Wraps CMSIS-Core 6.4.0 (`cm33.h`), per-SoC/core feature macros, L1 cache headers, and 240-entry external IRQ tables (`device_irqs.h`). |
| [`ll`](../components/ll/) | `:ll` | — | `sf32lb52x` (HCPU), `sf32lb57x` (HCPU & LCPU) | Header-only `static inline` register accessors (`ll_*.h`, `regs/*.h`, `common/*.h`) across 31–32 peripherals per series. |

---

## Startup, Clocking, Bootloader & Memory

For [XIP mode](build-and-configuration.md#select-the-boot-mode), `sdk.py build` copies the partition table, ROM flash table, image binaries, ELFs and programming manifest to the project's [firmware output directory](build-and-configuration.md#firmware-output-directory). The default location is `build/` beside `product.yaml`. [`sdk.py clean`](build-and-configuration.md#workspace-cache-and-cleanup) removes those published files while retaining compiled components in the workspace cache. The [application macro](../bazel/application.bzl) packages the same application as a volatile bundle with `--mode sram` when the image topology supports it.

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`startup`](../components/startup/) | `:startup` | `component.yaml` (`link.layout: firmware.ld.tpl`) | `cortex_m33` | 256-entry vector table, weak IRQ aliases, `Reset_Handler`, `MSPLIM`/`PSPLIM` guard, FPU and XIP I-cache enable, `.data`/`.bss` init, SRAM code in `.ramfunc`, Picolibc TLS setup, static constructors, retained RAM window, linker script template with `@ROM_LISTS@`/`@RAM_LISTS@`. |
| [`app_entry`](../components/app_entry/) | `:app_entry`, `:runner_api`, `:psram_api` | `component.yaml` (`link.entry: entry.c`) | Embedded (`os:none`) | Opens the console, calls `sf_app_prepare_psram()` before configured PSRAM initialization, sets up the MPU and heaps, runs optional test setup and starts the runtime. Records the final status in `sf_exit_status` on halt. |
| [`cxx`](../components/cxx/) | — | — | `cortex_m33` | ABI functions, `new` and `delete` for [C++ applications](runtime-and-memory.md#c-applications). `startup` links them on demand, so C images contain none. |
| [`fault`](../components/fault/) | `:fault` | `component.yaml` (`action: halt \| reset`) | `cortex_m33` | [Fault record](runtime-and-memory.md#fault-records-componentsfault) for every unhandled exception, report and reset hooks, optional reset policy. Linked by `startup`. |
| [`clock`](../components/clock/) | `:clock` | C API | Any target. Rates change on `sf32lb52x` and `sf32lb57x` HCPU | [Reads the clocks and changes HCLK](clock.md) from 12 to 240 MHz at run time, with the supply, the RTOS tick and attached drivers. Shares DLL2 between NOR and PSRAM and switches the [peripheral clock gates](clock.md#peripheral-clock-gates). Every image links it. |
| [`delay`](../components/delay/) | `:delay` | — | `cortex_m33` (`os:none`) | Bare-metal millisecond delay (`sf_poll_delay_ms`) and bounded wait (`sf_poll_until`) that sleep in WFI without using the SysTick vector. |
| [`ptab`](../components/ptab/) | `:generate`, `partition_table()` | `schema.json`, board `ptab.yaml` and project overlays | Host | Resolves [v3 partitions](flash-and-boot.md#project-overlays), aliases, storage and execution views. Exports YAML, per-image headers and usage reports. |
| [`ftab`](../components/ftab/) | `:ftab`, `:generate`, `:format`, `sifli_ftab()` | `format.py`, `ftab.h` | Host and firmware | Generates the ROM flash table from the resolved layout and linked images. The C reader uses the same binary format definition. |
| [`bootloader`](../components/bootloader/) | `:bootloader`, `:image`, `bootloader_image()` | `component.yaml` (`link.entry: bootloader.c`) | `sf32lb52x` and `sf32lb57x` HCPU (`baremetal`) | BL2 reads the FTAB, selects the crystal on SF32LB52, gives the NOR its own clock, selects an [update slot](flash-and-boot.md#update-slots) if the product has one, [checks the application's vectors, length and CRC-32](flash-and-boot.md#application-image-check) and transfers control to it. `:image` provides the same check for any loader. |
| [`nor`](../components/nor/) | `:manifest`, `:boot_controller`, `:controller`, `nor_product()`, `flash_product()` | `firmware.plan.json`, `flash.json` | Host | Assembles the [NOR programming set](flash-and-boot.md) and records addresses, byte counts, digests and embedded images. `:controller` gives firmware the MPI registers of the boot NOR. |
| [`flash_stub`](../components/flash_stub/) | `:core`, `:firmware`, `:stub_test`, `/sf32lb52:firmware`, `/sf32lb57:firmware` | [UART protocol](flash-stub.md) | `sf32lb52x` and `sf32lb57x` HCPU, core host-testable | [Reads, erases and programs the NOR](flash-stub.md) for a host over USART1. Runs from SRAM, decodes LZMA while it writes and verifies sectors with SHA-256. |
| [`mpu`](../components/mpu/) | `:mpu`, `:policy`, `:mpu_test` | `component.yaml` (`data_cache`, claims `<core>_mpu`) | `sf32lb57x` HCPU (policy host-testable) | Armv8-M MPU validation and initialization (`SF_MPU_SRAM`, `SF_MPU_WRITE_BACK`, `SF_MPU_UNCACHED`, `SF_MPU_NOR`) plus coordinated I-cache and D-cache enablement. |
| [`psram`](../components/psram/) | `:psram`, `:registry`, `:psram_test` | `component.yaml` (`controller`, claims peripheral) | `sf32lb57x` HCPU (registry host-testable) | External PSRAM driver registry and SF32LB57x driver for 16 MiB of Xccela or HyperBus PSRAM on MPI1, [selected by the package ID](runtime-and-memory.md#psram-types) (144 MHz DDR, delay-tap calibration, destructive address-line probe). |
| [`memory`](../components/memory/) | `:memory`, `:heap`, `:regions`, `:memory_test`, `:xip` | `component.yaml` (`size`, `region`, `allocator`, `cache`, `masters`, `reserved`) | Embedded (`heap`/`regions` host-testable) | [Default heap](runtime-and-memory.md#default-heap) for every image with `app_entry`. Multi-pool TLSF allocator, capability/DMA-master allocation (`sf_malloc*`), Picolibc libc interposition (`libc.c`), heap diagnostics, static DMA span validation (`sf_mem_dma_accessible`) and bus addresses for DMA masters (`sf_mem_master_address`). |

---

## Runtimes & RTOS Adapters

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`runtime`](../components/runtime/) | `:api`, `:time`, `:tick`, `:mutex`, `:semaphore`, `:runtime`, `:backend` | — | Embedded runtime, embedded and POSIX mutexes and semaphores | The `:backend` setting selects the image's runtime and its embedded mutex and semaphore ports. Exposes `sf_entry`, `sf_runtime_start`, `sf_app_main`, `sf_sleep_ms()`, non-recursive `sf_mutex_t` and counting `sf_sem_t`. Every runtime [idles in WFI](runtime-and-memory.md#idle). |
| [`baremetal`](../components/baremetal/) | `:baremetal`, `:mutex_port`, `:sem_port` | — | `os:none` (`//components/runtime:baremetal`) | Direct main-stack execution, WFI sleep timed by SysTick, and single-caller mutex ownership. |
| [`freertos`](../components/freertos/) | `:freertos`, `:headers`, `:mutex_port`, `:sem_port`, `:config`, `:defaults` | [Per-image `FreeRTOSConfig.h`](runtime-and-memory.md#kernel-configuration-per-image) | `cortex_m33` (`//components/runtime:freertos`) | FreeRTOS Kernel 11.2.0 (`ARM_CM33_NTZ`), 1 kHz tick, static-only allocation, `configUSE_PICOLIBC_TLS=1`, pre-scheduler boot mutex promotion. |
| [`rtx5`](../components/rtx5/) | `:rtx5`, `:headers`, `:mutex_port`, `:sem_port`, `:config`, `:defaults` | [Per-image `RTX_Config.h`](runtime-and-memory.md#kernel-configuration-per-image) | `cortex_m33` (`//components/runtime:rtx5`) | CMSIS-RTX 5.9.1, 1 kHz tick, static-only allocation, per-thread Picolibc TLS (`picolibc.patch`), pre-kernel boot mutex promotion. |

---

## Core Driver Framework, DMA & Peripherals

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`driver`](../components/driver/) | `:driver`, `:port` | — | Portable | Shared `sf_err_t` error enum, `sf_dma_event_t` / `sf_dma_callback_t`, and `sf_driver_port_t` controller claim/lock helper. |
| [`dma`](../components/dma/) | `:api`, `:dma`, `:dma_test` | `component.yaml` (`channel`, claims `dma`) | SF32LB52 and SF32LB57 HCPU, host-testable | [DMAC1 and GPDMA1](drivers.md#reserve-a-pool) channels 1–8 with generation-tagged leases. Memory copies and transfers of SPI1–2, USART1–3 or PTM1 support [blocking waits](drivers.md#synchronous-waits) and interrupts. Peripheral transfers also support circular DMA. |
| [`extdma`](../components/extdma/) | `:extdma` | C API | SF32LB52 HCPU | [Dedicated memory engine](peripherals.md#extended-dma) for word copies and fills with blocking and interrupt completion. |
| [`ezip`](../components/ezip/) | `:ezip`, `:info`, `:compile`, `ezip_images` and `ezip_animation` in `defs.bzl` | C API | SF32LB52 and SF32LB57 HCPU, compressor on the host | [Compressed images](ezip.md). Decodes whole images, areas or the frames of [animations](ezip.md#animations) to memory. The compressor turns PNG and GIF files into C arrays. |
| [`dma_probe`](../components/dma_probe/) | `:dma_probe` | — | SF32LB52 and SF32LB57 HCPU | Interrupt-context verification and controlled IRQ masking probe for testing circular DMA recovery. |
| [`output`](../components/output/) | `:output` | — | Portable | Portable logical digital output interface (`sf_output_open`, `sf_output_write`, `sf_output_latch`). |
| [`gpio`](../components/gpio/) | `:gpio` | — | SF32LB52 and SF32LB57 HCPU | [GPIO1](drivers.md#gpio-lines-and-edge-interrupts) input, push-pull output, latch readback and edge callbacks. The caller routes each pad. |
| [`timer`](../components/timer/) | `:timer`, `:pwm`, `:capture`, `:encoder` | C API | SF32LB52 and SF32LB57 HCPU | [GPTIM1 and GPTIM2](peripherals.md#general-purpose-timers-and-pwm), one-shot and periodic interrupts, four channels for PWM or [edge capture](capture.md), and [quadrature counting](capture.md#quadrature-encoders). |
| [`atim`](../components/atim/) | `:atim` | C API | SF32LB52 and SF32LB57 HCPU | [Advanced timer](atim.md) with 32-bit counter, repetition and four primary PWM outputs. ATIM2 is available on SF32LB57. |
| [`btim`](../components/btim/) | `:btim` | C API | SF32LB52 and SF32LB57 HCPU | [BTIM1–2](timekeeping.md#basic-timers) with 32-bit counters, one-shot and periodic update callbacks. |
| [`lptim`](../components/lptim/) | `:lptim` | C API | SF32LB52 and SF32LB57 HCPU | [LPTIM1–2](timekeeping.md) with a 24-bit counter driven by LPCLK or PCLK2. |
| [`rtc`](../components/rtc/) | `:api`, `:rtc`, `:calendar_test` | C API | SF32LB52 and SF32LB57 HCPU | [RTC](timekeeping.md#rtc-calendar) snapshots, explicit calendar setup and daily alarms. |
| [`power`](../components/power/) | `:power`, `:lock` | C API | SF32LB52 and SF32LB57 HCPU, `:lock` is portable | [Light sleep](power.md) with timeout, RTC and GPIO wake sources. Drivers hold the clocks while hardware is active. |
| [`analog`](../components/analog/) | `:analog` | Internal | SF32LB52 and SF32LB57 HCPU | Serializes access to the shared analog reference and restores power settings after conversion. |
| [`gpadc`](../components/gpadc/) | `:gpadc` | C API | SF32LB52 and SF32LB57 HCPU | [Single-ended readings and ordered scans](analog.md), including the internal battery monitor. |
| [`tsen`](../components/tsen/) | `:tsen` | C API | SF32LB52 HCPU | [Die temperature readings](analog.md) in thousandths of a degree Celsius. |
| [`audio`](../components/audio/) | `:audio`, `:codec`, `:audio_test` | C API | Portable, `:codec` on SF32LB52 and SF32LB57 HCPU | [Audio middleware](audio.md). Mixes tracks into an output and shares an input between readers, with gains, ducking by priority and blocking queues. `:codec` is the [endpoint](audio.md#codec-endpoint) for the speaker output and microphone input of the chip, with the [equalizer](audio.md#equalizer) of the output. |
| [`audio`](../components/audio/) | `:port` | Internal | SF32LB52 and SF32LB57 HCPU | Shared controller ownership, clock and reset for the audio drivers. |
| [`audprc`](../components/audprc/) | `:api`, `:audprc` | C API | SF32LB52 and SF32LB57 HCPU | [Audio processor](audio.md#audio-processor-and-codec-drivers). Plays and captures 16-bit mono rings on DMA with a callback per period and sets the equalizer of the playback path. |
| [`audcodec`](../components/audcodec/) | `:api`, `:audcodec` | C API | SF32LB52 and SF32LB57 HCPU | [Analog codec](audio.md#audio-processor-and-codec-drivers). Powers the references, the audio PLL, the output and the microphone, and sets volume and mute. |
| [`pdm`](../components/pdm/) | `:api`, `:pdm` | C API | SF32LB52 and SF32LB57 HCPU | [PDM microphone](audio.md#pdm-microphone-capture) gain control and finite mono or stereo capture. |
| [`i2s`](../components/i2s/) | `:api`, `:i2s` | C API | SF32LB52 and SF32LB57 HCPU | [16-bit stereo I²S](audio.md) capture and playback on supported instances. |
| [`sdcard`](../components/sdcard/) | `:sdcard` | C API | SF32LB52 and SF32LB57 HCPU | [Native SD memory](peripherals.md#sd-memory-cards) identification and 512-byte sector reads and writes on a one-bit or four-bit bus. |
| [`ptc`](../components/ptc/) | `:ptc` | C API | SF32LB52 HCPU | [PTC1](ptc.md) counts selected timer events in four internal scratch registers. |
| [`ptm`](../components/ptm/) | `:ptm`, `:ptmc`, `:compile`, `ptm_library` in `defs.bzl` | C API | SF32LB57 HCPU, compiler on the host | [Programmable I/O with PTM1](ptm.md). Runs programs of the [PTM language](ptm-language.md), the [assembler](ptm-assembler.md) or C macros on four cores. |
| [`wdt`](../components/wdt/) | `:wdt` | C API | SF32LB52 and SF32LB57 HCPU | [HCPU watchdog](peripherals.md#watchdog) reset mode (WDT1 on SF32LB52, IWDT on SF32LB57), explicit start, feed and synchronized stop. |
| [`efuse`](../components/efuse/) | `:efuse` | C API | SF32LB52 and SF32LB57 HCPU | [Read-only 16-byte factory ID](peripherals.md#device-id-and-random-bytes). |
| [`rng`](../components/rng/) | `:rng` | C API | SF32LB52 and SF32LB57 HCPU | [Hardware random bytes](peripherals.md#device-id-and-random-bytes), internal seed generation and lockup detection. |
| [`crc`](../components/crc/) | `:crc`, `:software` | C API | SF32LB52 and SF32LB57 HCPU, `:software` on any target | [Hardware checksums](peripherals.md#crc1) for unaligned byte buffers. `:software` computes a streaming CRC-32 without the controller. |
| [`gpio_out`](../components/gpio_out/) | — (config-only) | `component.yaml` (`pin`, claims `pin`) | Any board | Reserves a logical output alias in the build plan. The application or BSP implements any physical connection. |
| [`i2c`](../components/i2c/) | `:api`, `:i2c` | — | SF32LB52 and SF32LB57 HCPU | Hardware access for I²C1–4 with idle-line checks, 100 or 400 kHz timing and repeated START. The caller routes SCL and SDA before opening. |
| [`i2c_master`](../components/i2c_master/) | `:api`, `:i2c_master` | — | SF32LB52 and SF32LB57 HCPU, host-testable | Each controller owns an independent bus lock and supports [blocking](drivers.md#synchronous-waits) and cancellable interrupt transfers. A caller-owned `sf_i2c_device_t` holds the borrowed bus, 7-bit address and optional transfer rate. |
| [`sht30`](../components/sht30/) | `:sht30` | — | Portable over `i2c_master` and `runtime:time` | Single-shot measurements and CRC-checked decoding of complete frames with `sht30_decode`. Other clients can use the bus during conversion. |
| [`spi`](../components/spi/) | `:spi`, `:cs`, `:spi_test`, `:spi52_test` | — | SF32LB52 and SF32LB57 HCPU, host-testable | SPI1 and SPI2 adapters for modes 0–3, up to 24 MHz, internal loopback, DMA and error interrupts. External devices supply an `sf_spi_cs_t` callback and context. |
| [`spi_device`](../components/spi_device/) | — (config-only) | `component.yaml` (`mode`, `clock_hz`) | Any target | `spi_device_bindings` emits device settings. Supply chip select in C for external devices. |
| [`spi_master`](../components/spi_master/) | `:api`, `:spi_master`, `:spi_master_test` | `component.yaml` (`controller`, `loopback`, `dma`, claims controller) | SF32LB52 and SF32LB57 HCPU, host-testable | Independent buses and [caller-owned devices](drivers.md#open-a-bus-and-select-a-device) with polling, blocking DMA, asynchronous DMA and circular transfers. |
| [`uart`](../components/uart/) | `:uart`, `:fake_sf32lb52`, `:fake_sf32lb57` | — | SF32LB52 and SF32LB57 HCPU, host-testable | USART1–3 controller registers, 8N1 setup, inherited console, DMA and interrupt routing. |
| [`uart_driver`](../components/uart_driver/) | `:api`, `:uart_driver`, `:dma`, `*_test` | — | SF32LB52 and SF32LB57 HCPU, host-testable | Per-controller polling, blocking TX DMA, simultaneous asynchronous TX and RX, TX completion at `TC` and circular DMA. |
| [`aw9523`](../components/aw9523/) | `:aw9523` | — | Portable (over `i2c_master`) | AW9523 output control on ports 0 and 1 with chip ID probe, readback and restoration of the selected bits. |
| [`tca9555`](../components/tca9555/) | `:tca9555` | C API | Portable (over `i2c_master`) | TCA9555 output control on 16 lines with readback, input levels and release. |
| [`display`](../components/display/) | `:display` | Header-only C API | Host and firmware | Borrowed [pixel output](display.md#implement-a-display) for rectangle transfers and framebuffer presentation. |
| [`lcdc`](../components/lcdc/) | `:lcdc`, `:dpi` | C API | SF32LB57 HCPU | [LCDC1](display.md#reuse-on-a-custom-board) QSPI register access, asynchronous RGB565 transfers and single or double-buffered DPI scanout. Both modes use the image's LCDC access grants. |
| [`co5300`](../components/co5300/) | `:co5300` | C API | QSPI LCDC | CO5300 setup for 390 × 450 and 480 × 480 modules, synchronous writes, a Display transfer view, brightness and sleep. |
| [`htm_h070a20`](../components/htm_h070a20/) | `:htm_h070a20` | C API | SF32LB57 HCPU | A01 panel timing and line buffers for a 1024 × 600 RGB565 source. |
| [`lvgl`](../components/lvgl/) | `:lvgl`, `:config`, `:defaults` | [Project source and per-image `lv_conf.h`](display.md#configure-lvgl) | Host and firmware | SDK releases (9.4.0 by default or 9.3.0), a pinned archive or a local checkout. Supports custom BUILD files and patches. |
| [`lvgl_display`](../components/lvgl_display/) | `:lvgl_display` | C API | Host and firmware | [LVGL binding](display.md#refresh-and-lifetime) for Display with asynchronous flushes, one or two draw buffers and retry. |
| [`lvgl_demo`](../components/lvgl_demo/) | `:lvgl_demo` | C API | Example UI | A shared LVGL view for the [two SF32LB57-LCD products](display.md). |
| [`flash`](../components/flash/) | `:flash`, `:sf57` | `component.yaml` (XIP check), [ptab partitions](storage.md#partitions) | SF32LB57 HCPU XIP, host-testable | Bounded reads, writes and erases of the [boot NOR](storage.md) while executing from it. |
| [`nvs`](../components/nvs/) | `:nvs` | C API | Over `flash` | [Power-fail safe settings](storage.md#settings) with static storage. |
| [`littlefs`](../components/littlefs/) | `:littlefs` | C API, project source | Over `flash` | [littlefs](storage.md#files) 2.11.2, a pinned archive or a local checkout with static buffers. |
| [`ota`](../components/ota/) | `:ota`, `:record` | C API, [ptab slots](storage.md#updates) | Over `flash`, records shared with BL2 | [Application updates](storage.md#updates) with one trial start and rollback. |
| [`log`](../components/log/) | `:api`, `:log`, `:stdio`, `:log_test` | — | Portable | Structured logging (`SF_LOGE`..`SF_LOGV`), compile-time stripping, 8 tag overrides, custom synchronous sinks, static 192-byte formatter, weak `sf_log_write`. `:stdio` connects `printf` to it. |
| [`console`](../components/console/) | `:console`, `:enabled` | `component.yaml` (`uart`, `baud_rate`, `tx`, `rx`, claims peripheral) | SF32LB52 and SF32LB57 HCPU | Optional [UART console](logging.md#uart-console) for logs, `printf` and fault records. |

---

## Board Profiles and BSP Libraries

Use `part` for a concrete chip or `board` for a board profile. The [`minimal`](../examples/minimal/) and [`direct`](../examples/direct/) products default to SF32LB57GYD7N6 and SF32LB52JUD6 respectively. Both omit the board constraint by default. [`sdk.py set-target` and `build --target`](build-and-configuration.md#select-a-board-or-part) select a different board or part while preserving the application's `deps`.

Each `components/boards/<board>/` package defines a board constraint and separate BSP targets. A project can hold [its own boards](build-and-configuration.md#authoring-a-project-board) in the same layout. For example, `board: nano` selects the `//components/boards/nano` constraint. The [Nano SHT30 application](../examples/nano_sht30/BUILD.bazel) adds `@sifli_sdk//components/boards/nano:i2c` to its `deps` to use the Nano I²C helper.

| Component | Key Bazel targets | Platform scope | Responsibilities |
| --- | --- | --- | --- |
| [`boards`](../components/boards/) | `//components/boards:board`, `//components/boards/sf32lb52-lcd`, `//components/boards/sf32lb57-lcd`, `//components/boards/mosaico`, `//components/boards/nano`, `//components/boards/lab` | Board products | Metadata and platform constraints. Each package, in the SDK or in a project, supplies `board.yaml` and can supply `ptab.yaml` for NOR products. Selecting a profile alone performs no peripheral I/O. |
| [SF32LB57-LCD helpers](../components/boards/sf32lb57-lcd/BUILD.bazel) | `//components/boards/sf32lb57-lcd:console`, `:i2c`, `:rgb` | `sf32lb57x` HCPU, host tests for I²C and RGB | Open the ROM console or I²C1 explicitly. RGB borrows a bus, probes the AW9523, serializes LED operations and restores claimed pins on close. |
| [SF32LB57-LCD SPI wiring](../components/boards/sf32lb57-lcd/spi.h) | `//components/boards/sf32lb57-lcd:spi` | `sf32lb57x` HCPU | Routes external SPI1, provides active-low chip selects on PA29 or PA30 and restores pad state on close. |
| [SF32LB57-LCD microphone](audio.md#sf32lb57-lcd-microphone) | `//components/boards/sf32lb57-lcd:pdm` | `sf32lb57x` HCPU | Borrows I²C1 for the AW9523 P0.4 power enable and routes PDM1 on PA55–PA56. |
| [SF32LB57-LCD SD socket](../components/boards/sf32lb57-lcd/sdcard.h) | `//components/boards/sf32lb57-lcd:sdcard` | `sf32lb57x` HCPU | Opens SDMMC1 in one-bit mode and restores PA08–PA10 on close. |
| [SF32LB57-LCD displays](display.md) | `//components/boards/sf32lb57-lcd:qspi`, `:dpi` | `sf32lb57x` HCPU | The caller selects a module and lends I²C1 to the BSP for reset. DPI also reserves GPTIM2 for backlight control. |
| [SF32LB57-LCD PSRAM setup](../components/boards/sf32lb57-lcd/psram.c) | `//components/boards/sf32lb57-lcd:psram` | `sf32lb57x` HCPU | Implements the standard entry’s PSRAM preparation hook with the SF32LB57x PSRAM driver. |
| [SF32LB57-LCD runners](../components/boards/sf32lb57-lcd/runner.h) | `//components/boards/sf32lb57-lcd:runner`, `:blink_runner` | `sf32lb57x` HCPU | Link one runner for the serial protocol, log sink and borrowed console. `:blink_runner` also opens I²C1 and RGB and implements `sf_output_*` with hardware readback. |
| [Mosaico helpers](hardware-and-silicon.md#mosaico--sf32lb57-core-board) | `//components/boards/mosaico:i2c`, `:expander`, `:display` | `sf32lb57x` HCPU | Open I²C2, switch the supplies on the TCA9555 and open the 480 × 480 panel. |
| [Nano output](../components/boards/nano/output.c) | `//components/boards/nano:output` | `sf32lb52x` HCPU | Opens GPIO1 and routes `probe` and `aux` to PA41 and PA42 for the portable output API. |
| [Nano I²C](../components/boards/nano/i2c.h) | `//components/boards/nano:i2c` | SF32LB52 HCPU | `sf_nano_i2c_open(&bus)` opens I²C1 at 100 kHz on PA41 (SCL) and PA42 (SDA). Reserve both pads for the bus while in use. |
| [Lab runner](../components/boards/lab/runner.c) | `//components/boards/lab:runner` | `mps2_an505` main | Supplies virtual output latches, a startup check, semihosted logging and QEMU exit. |

The [pinmux52 example](../examples/pinmux52/main.c) selects `part: sf32lb52jud6` and routes I²C1 SCL to PA41. SDA uses the runtime value `data_pad`, which defaults to PA42. To try another pad, stop at `sf_entry()` in a debugger, set `data_pad`, resume execution and inspect `route_status`. The example ends after routing, with no controller driver or BSP linked.

The [Nano](../examples/nano_sht30/) and [SF32LB57-LCD](../examples/sf32lb57_lcd_sht30/) SHT30 examples link the same [sensor driver](../components/sht30/) and their board’s `:i2c` helper. Nano exposes the result in the debugger. SF32LB57-LCD also links `:runner` to print it over UART.

---

## Bluetooth LE Stack

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`hci`](../components/hci/) | `:hci` | — | Portable | Single-host H4 HCI transport interface (`sf_hci_write`, `sf_hci_read`, `sf_hci_set_rx_callback`, `sf_hci_stop`). |
| [`ble_controller`](../components/ble_controller/) | `:patch`, `:controller`, `:queue` (`defs.bzl: embed_controller`) | `component.yaml` (`link.rom: bluetooth`, `layout: patch.ld.tpl`, `entry: lcpu.c`) | `sf32lb57x` LCPU (`:patch`) & HCPU (`:controller`) | LCPU Bluetooth ROM extension image, HCPU embedding helper, RF calibration, hardware patch loading, LCPU boot handshake, and IPC ring H4 transport with a receive interrupt. HCLK [stays constant](clock.md#what-the-drivers-do) from its start on. |
| [`bluetooth`](../components/bluetooth/) | `:beacon` + `@sifli_bluetooth` aliases | `component.yaml` (`link.target: beacon`, `local_name`, `interval_ms`, `scan_ms`) | HCPU with `ble_hci` | Freestanding H4 BLE passive scanner and non-connectable advertiser (`sf_ble_beacon_start`, `sf_ble_beacon_check`). |
| [`ble_host`](../components/ble_host/) | `:ble_host`, `:stack`, `:freertos_port` | `component.yaml` (`rom_lists`/`ram_lists`, `local_name`, `interval_ms`, `bonds`) | HCPU with `ble_hci` + `freertos` | Peripheral Zephyr BLE Host (GAP/GATT/ATT/L2CAP, 247-byte MTU) ported statically onto FreeRTOS with zero dynamic heap. Sleeps until the controller interrupts and [reports fatal link errors](bluetooth.md#fatal-errors). Optional LE Secure Connections [pairing with bonds in NVS](bluetooth.md#pairing-and-bonds). |

---

## Applications, Benchmarks & Utilities

| Component | Key Bazel Targets | Contract | Platform Scope | Capabilities |
| --- | --- | --- | --- | --- |
| [`pulse`](../components/pulse/) | `:pulse`, `:trace` (`bindings.bzl: pulse_bindings`) | `component.yaml` (`enabled`, `pin`, `period_ms`, `duty_percent`, `cycles`, `trace`, `rising_only`, feature `pulse.trace`) | Portable | Timed logical output pulse train generator with latch verification and optional edge tracing. |
| [`blink`](../components/blink/) | `:blink` (`defs.bzl`, `blink_image`, `blink_product`) | — | Portable | Runs configured `pulse` instances. Supply an output implementation in the image dependencies and a text sink when tracing. |
| [`coremark`](../components/coremark/) | `:coremark` (`bindings.bzl: coremark_bindings`, `defs.bzl: benchmark_image`) | `component.yaml` (`iterations`, `optimization`, features `coremark.fast`/`coremark.size`) | Bare-metal with `text_log` | EEMBC CoreMark 1.02 benchmark port using Cortex-M33 DWT cycle counter (`sf_coremark_run`). |
