# Hardware & Silicon

## Choose a part or a board

Set exactly one of `part` and `board` in `product.yaml` as the project default. Both choices use the same image layout checks, runtime selection and Bazel transitions.

| Product field | Build inputs | Example |
| --- | --- | --- |
| `part: sf32lb52jud6` | Exact SiliconSchema variant and the SF32LB52x platform | [Direct SRAM startup](../examples/direct/product.yaml) |
| `part: sf32lb57gyd7n6` | Exact SiliconSchema variant and the SF32LB57x platform | [Minimal SRAM application](../examples/minimal/product.yaml) |
| `board: sf32lb52-lcd` | SF32LB52-LCD profile with SF32LB525UC6 and the MPI2 NOR of the module | [SF32LB52-LCD test product](../tests/sf32lb52_lcd/product.yaml) |
| `board: nano` | Nano profile with SF32LB52JUD6 and its SRAM layout | [Nano SHT30 application](../examples/nano_sht30/product.yaml) |
| `board: sf32lb57-lcd` | Platform, part, board capabilities, storage and named bindings | [SHT30 application](../examples/sf32lb57_lcd_sht30/product.yaml) |
| `board: sf32lb58-core` | SF32LB58-DevKit-Core profile with SF32LB586VDD36 and dual MPI1/MPI2 PSRAM | [CoreMark & PSRAM benchmark](../examples/sf32lb58_core_coremark/product.yaml) |
| `board: mosaico` | Mosaico profile with SF32LB57EYBBN6 and the MPI3 NOR of the module | [LVGL application](../examples/mosaico_lvgl/product.yaml) |

For a **part-only** product, choose a supported SF32LB52x, SF32LB57x or SF32LB58x part number. The SoC profile defines cores, ABIs, runtimes, SRAM views, handoff clocks and reservations. The image can use `app_entry` or a custom bare-metal entry. The [direct example](../examples/direct/main.c) supplies its own `sf_entry()`, initializes GPIO1 line 41 and routes `SF_GPIO` to `SF_PA41` in C. Use an SRAM loader that meets the handoff assumptions. NOR partitioning and board-specific PSRAM settings require a board profile.

Use `sdk.py init` with `--part` to create a project from the minimal template. Implement `sf_app_main()` in the generated `main.c`.

```sh
sdk.py init ../my_chip --part SF32LB52JUD6
cd ../my_chip
sdk.py plan
sdk.py build
sdk.py build --target nano
```

The final command builds the same application with the Nano profile for one invocation. Use `sdk.py set-target nano` to keep that selection locally or `sdk.py set-target --reset` to return to the part from `product.yaml`. [Target selection](build-and-configuration.md#select-a-board-or-part) leaves the application's wiring and linked libraries unchanged.

Each board has one package under `components/boards/`, either in the [SDK](../components/boards/) or beside the project's `product.yaml`. See [Authoring a project board](build-and-configuration.md#authoring-a-project-board) for a template. The package's [`BUILD.bazel`](../components/boards/sf32lb57-lcd/BUILD.bazel) defines separate targets for the board constraint and the BSP libraries.

- The **board profile** in [`board.yaml`](../components/boards/sf32lb57-lcd/board.yaml) adds build settings to the SoC profile. Selecting `board: sf32lb57-lcd` sets the `//components/boards:board` constraint to `//components/boards/sf32lb57-lcd`. This leaves UART, I²C and the RGB LED unopened.
- **BSP libraries** provide board-specific C functions. For example, the [SF32LB57-LCD sensor application](../examples/sf32lb57_lcd_sht30/BUILD.bazel) adds `@sifli_sdk//components/boards/sf32lb57-lcd:i2c` to its Bazel `deps` and calls `sf32lb57_lcd_i2c_open(&bus)` to open the bus.

The application or an explicitly linked runner controls when each device opens. Only resources declared to the build participate in its conflict checks. The application coordinates any further hardware use in C.

### Package limits for SF32LB57 boards

The part selected in `board.yaml` determines which SDK features a board can use.

- **NOR and XIP** work with NOR inside the package on MPI2, or with external NOR on MPI3 when the package has none. SF32LB575UCNN6, SF32LB577UDNN6 and SF32LB57EYBBN6 belong to the second group. Describe an external device by [type and size](build-and-configuration.md#authoring-a-project-board). The ROM selects the boot device from the package ID and, for external devices, from the bootstrap pins. BL2 and `sdk.py flash` do not support the MPI1 NOR of SF32LB579V6EN6.
- **PSRAM** support covers the packages with 16 MiB on MPI1: SF32LB57GYD7N6, SF32LB57GVD776, SF32LB577UDNN6 and SF32LB577VD776. The [driver](../components/psram/sf57.c) selects the [type of the memory](runtime-and-memory.md#psram-types) from the package ID and reports a setup failure for other sizes. Applications for the remaining parts can leave the PSRAM unused.
- **Bluetooth** starts only on the chip revision fitted on SF32LB57-LCD. The [controller](../components/ble_controller/controller.c) compares the complete chip ID and refuses other packages.
- **`sdk.py run --mode sram`** accepts only the packages and chip revisions fitted on SF32LB57-LCD and Mosaico. Load an SRAM build on any other package with a debugger.

SF32LB57-LCD is the reference for hardware tests. On [Mosaico](#mosaico--sf32lb57-core-board), only the functions listed there are tested. For any other SF32LB57 part, a successful build confirms the configuration and says nothing about electrical behavior.

### Choose wiring in C

A standalone application that chooses its own wiring adds `@sifli_sdk//components/pinmux` to its C library’s `deps` and includes [`components/pinmux/pinmux.h`](../components/pinmux/pinmux.h). The image transition supplies the exact part through [`//bazel:part`](build-and-configuration.md#build-settings--platform-constraints), including for products that omit `board`. Use [`sf_pin_connect()` or `sf_pin_configure()`](pinmux.md) to set up each pad. The SDK checks the route against the chip and package. The application chooses when it is safe to change that pad.

The [pinmux52 example](../examples/pinmux52/) shows how to choose I²C1 routes in the application on SF32LB52JUD6. The [Nano](../components/boards/nano/i2c.c) and [SF32LB57-LCD](../components/boards/sf32lb57-lcd/i2c.c) helpers route SCL and SDA with pull-ups and input enabled, then open the controller. Additional devices use the same bus handle and leave those pads alone. See [I²C bus setup](drivers.md#open-a-bus) for custom wiring.

---

## Supported Boards

### `sf32lb57-lcd` — SF32LB57-DevKit-LCD

- **SoC / Part**: `SF32LB57x` / `SF32LB57GYD7N6` (N16R16: 16 MiB MPI1 PSRAM + 16 MiB MPI2 NOR Flash)
- **Cores & ABIs**:
  - **HCPU**: Cortex-M33 (`aapcs_vfp`, FPU + I-cache + D-cache + SAU, 12 MPU slots). Default handoff clock: 48 MHz; [adjustable from 12 to **240 MHz**](clock.md) at run time. Supports `freertos`, `baremetal`, and `rtx5`. Capabilities: `text_log` (plus `ble_hci` when the Bluetooth ROM extension is embedded).
  - **LCPU**: Cortex-M33 (`aapcs_soft`, no FPU/SAU). 48 MHz standalone RAM handoff or 24 MHz under the Bluetooth ROM service. Supports `baremetal`.
- **Memory & Reservations**:
  - `hp_sram` (`hpsys_ram`, DMA masters `gpdma1` and `lcdc`), with `rom_scratch` (`+0`, 64 KiB) reserved through the BL2 handoff and `ipc` (`+0x7f800`, 2 KiB) permanently reserved.
  - `lp_sram` (`lpsys_ram`, 24 KiB software window), with `lp_mailbox` (`+0x5c00`, 1 KiB) reserved.
  - `lp_extra` (56 KiB at `0x20406000`), hosting the Bluetooth ROM service (`+0xa000`, 13.5 KiB code plus ROM heap, exchange memory, and IPC rings).
  - `mpi1_psram` (16 MiB PSRAM at `0x60000000`, 144 MHz, driver `sf57_psram`, uncached pool masters `gpdma1` and `lcdc`).
  - `mpi2_nor` (16 MiB XIP NOR flash, with the application's code partition readable by `gpdma1` and `lcdc`).
- Ordinary SF32LB57-LCD applications [execute from NOR by default](build-and-configuration.md#select-the-boot-mode). With `--mode sram`, the SoC supplies the HCPU application's [code and RAM ranges](flash-and-boot.md#how-the-ram-runner-works).
- The [SoC profile](../components/soc/sf32lb57x/platform.yaml) provides `hcpu_mpu`, `mpi1`, `spi1`, `spi2` and `dma1_ch1` through `dma1_ch8`.
- The [board profile](../components/boards/sf32lb57-lcd/board.yaml) adds the memory devices and logical outputs `red`, `green` and `blue`. The profile supplies USART1 at 1000000 baud for the [`console`](logging.md#uart-console) component. The [BSP](../components/boards/sf32lb57-lcd/) can also use the ROM console directly and supplies C helpers for I²C, LEDs, external SPI, [the digital microphone](audio.md#sf32lb57-lcd-microphone), [the SD socket](peripherals.md#sd-memory-cards), [QSPI and DPI displays](display.md) and PSRAM preparation.

### `sf32lb58-core` — SF32LB58-DevKit-Core

- **SoC / Part**: `SF32LB58x` / `SF32LB586VDD36` (SiP with dual 16 MiB x16 HPI PSRAM on `MPI1` and `MPI2`)
- **Cores & ABIs**:
  - **HCPU**: Cortex-M33 (`aapcs_vfp`, FPU + I-cache + D-cache, 12 MPU slots). Default handoff clock: 48 MHz; [adjustable from 12 to **240 MHz**](clock.md) at run time (`PCLK1 = 60 MHz`, `PCLK2 = 7.5 MHz` at 240 MHz). Supports `freertos`, `baremetal`, and `rtx5`.
  - **LCPU**: Cortex-M33 (`aapcs_soft`, no FPU/SAU). Supports `baremetal`.
- **Memory & Reservations**:
  - `hp_itcm` (128 KiB C-Bus ITCM+RETM at `0x00010000`), available for zero-wait-state code placement via `sram.yaml`.
  - `hp_sram` (`hpsys_ram`, 2.5 MiB at `0x20000000`, DMA masters `dmac1`, `extdma`, `lcdc`, `epic`, `ezip`), with `rom_scratch` (`+0`, 64 KiB, boot-only), `ipc` (`+0x1ff000`, 4 KiB) and `acpu_sram` (`+0x200000`, 512 KiB) reserved.
  - `mpi1_psram` (16 MiB at `0x60000000`) and `mpi2_psram` (16 MiB at `0x62000000`), both 144 MHz DDR (`DLL2 = 288 MHz`; `sf58_psram` also supports 168 MHz DDR / `DLL2 = 336 MHz`) x16 HPI PSRAM, supporting independent write-back and uncached DMA pools.
- **Execution**: Volatile SRAM/ITCM execution via SWD debugger (`sram.yaml` maps CoreMark hot code into `hp_itcm`).
- **Console**: USART1 on PA31 (TXD) and PA32 (RXD) at 1,000,000 baud via the onboard CH342K USB-UART0.

| Target | Entry point | Wiring & Ownership |
| --- | --- | --- |
| [`:psram`](../components/boards/sf32lb58-core/psram.c) | `app_entry` hook | Enables the board's external 1.8 V SiP rail via `PBR0`, locks HCLK at 240 MHz via `sf58_psram_prepare()`, and initializes `MPI1` and/or `MPI2` 16 MiB x16 HPI PSRAM. |
| [`:console`](../components/boards/sf32lb58-core/console.h) | `sf32lb58_core_console_open(&uart)` | Routes PA31/PA32 and opens USART1 at 1 Mbaud, 8N1. |
| [`:runner`](../components/boards/sf32lb58-core/runner.h) | `sf32lb58_core_runner_console()` | Connects `sf_log_write` and `printf` to USART1 and emits `SF32LB58-CORE PASS/FAIL` markers. |
| [`:i2c`](../components/boards/sf32lb58-core/i2c.h) | `sf32lb58_core_touch_i2c_open(&bus)` | Routes I²C4 on PA60 (SCL) and PA59 (SDA) at 400 kHz. |

### `mosaico` — SF32LB57 core board

- **SoC / Part**: `SF32LB57x` / `SF32LB57EYBBN6`, on the SF32LB57-MOD-WD module with chip ID `0xC2050F01`
- **Execution**: NOR XIP by default. `sdk.py run --mode sram` loads a volatile image and leaves the NOR alone.
- **NOR**: 16 MiB on MPI3 with JEDEC ID `85 20 18`, at `0x14000000`. It occupies PA12 to PA17, which the profile reserves. The [partition table](../components/boards/mosaico/ptab.yaml) has the offsets of SF32LB57-LCD, so the application executes at `0x14020000`. [Storage and updates](storage.md) work as on SF32LB57-LCD with `region: mpi3`.
- **Clock**: 48 MHz at handoff and [12 to 240 MHz](clock.md) at run time. The NOR runs at 72 MHz.
- **Console**: USART1 on PA18 and PA19 through the onboard CH343P. RTS switches the 3.3 V supply, so a program that opens the port with RTS asserted turns the board off. The profile supplies these settings for the [`console`](logging.md#uart-console) component. Link the [SF32LB57-LCD runner](../components/boards/sf32lb57-lcd/runner.h) for `sdk.py run`. It prints its `SF32LB57-LCD` markers on this board as well.

| Target | Entry point | Wiring |
| --- | --- | --- |
| [`:i2c`](../components/boards/mosaico/i2c.h) | `sf_mosaico_i2c_open(&bus)` | I²C2 on PA24 (SCL) and PA25 (SDA) at 100 kHz, with the TCA9555 expander at `0x20`, the AW32001 charger at `0x49`, an LSM6DS3TR-C at `0x6A` and two BMM150 at `0x11` and `0x12` |
| [`:expander`](../components/boards/mosaico/expander.h) | `sf_mosaico_expander_open(bus)` | Supplies and resets on the [TCA9555](drivers.md#tca9555-ic-io-expander-componentstca9555) |
| [`:display`](../components/boards/mosaico/display.h) | `sf_mosaico_display_open(bus, &panel)` | [480 × 480 CO5300 panel](display.md#mosaico-panel) |

- **The expander keeps its outputs across a CPU reset.** The first open switches everything off except the sensor supply, which also feeds the pull-ups of I²C2. Without that supply the bus stops and the expander is out of reach, so the BSP offers no way to switch it off.
- **The display wiring differs from the V1.0 schematic.** On the tested board DIO0 is on PA47, CLK on PA48, DIO2 on PA49 and the touch clock on PA50. The schematic shows the touch clock on PA47 and shifts the other three by one pad. The external pull-ups on PA46 and PA50 identify the touch bus. Check a board of another revision before you connect its panel.
- The SDK has no driver for the charger, the touch controller and the sensors. Do not write charger registers without the data of the connected battery.
- NOR boot, `sdk.py flash`, [updates and settings](storage.md#check-updates-on-your-board), light sleep, the panel, the expander, LVGL and the [EZIP decoder](ezip.md) are tested at 48 MHz and 240 MHz. Bluetooth, PSRAM, audio, the SD socket and USB are not. The active level of the antenna switch is not known.

### `sf32lb52-lcd` — SF32LB52-DevKit-LCD

- **SoC / Part**: `SF32LB52x` / `SF32LB525UC6` on the N16R8 module, with chip ID `0xC2040303`
- **Execution**: NOR XIP by default. `sdk.py run` does not load SRAM images on SF32LB52.
- **NOR**: 16 MiB on MPI2 at `0x12000000`, outside the package. It occupies PA12 to PA17, which the profile reserves. The [partition table](../components/boards/sf32lb52-lcd/ptab.yaml) has the offsets of SF32LB57-LCD, so the application executes at `0x12020000`.
- **Clock**: 48 MHz at handoff and [12 to 240 MHz](clock.md) at run time. BL2 [switches the HCPU to the crystal](flash-and-boot.md#bl2-bootloader-componentsbootloader) and runs the NOR at 72 MHz.
- **Console**: USART1 on PA18 and PA19 through the onboard USB-UART. The profile supplies these settings for the [`console`](logging.md#uart-console) component.
- **Reset**: RTS and DTR do not reset the chip. `sdk.py flash` restarts it over the debug link.
- **Start time**: The boot ROM waits about 1.9 seconds before it starts BL2. [`hello`](../examples/hello/) follows about 30 ms later.
- NOR boot, `sdk.py flash`, FreeRTOS, the console, logs, the default heap and the [EZIP decoder](ezip.md) are tested at 48 MHz and 240 MHz. [Clock changes](clock.md), the timers, GPADC, the chip ID and the die temperature are tested at every rate. DMA from NOR, PSRAM, the display and the other peripherals are not tested. The [storage components](storage.md) support SF32LB57 only.

Select the board for an application without board-specific libraries, such as `hello`.

```sh
cd examples/hello
sdk.py set-target sf32lb52-lcd
sdk.py flash --port "$PORT"
```

### `nano` — SF32LB52-DevKit-Nano

- **SoC / Part**: `SF32LB52x` (`SF32LB52_X` / `SF32LB52JUD6`)
- The HCPU uses Cortex-M33 with `aapcs_vfp`, FPU and a 48 MHz debugger handoff. Supported runtimes are `baremetal`, `freertos` and `rtx5`.
- **Memory**: `hp_sram` (`hpsys_ram`, DMA masters `dmac1`, `extdma` and `ezip`) with `mailbox` (`+0x7fc00`, 1 KiB) reserved.
- The [SoC profile](../components/soc/sf32lb52x/platform.yaml) provides `spi1`, `spi2` and `dma1_ch1` through `dma1_ch8`. The [Nano DMA example](../examples/nano_dma/) runs two independent SRAM copies without external wiring.
- **Console**: USART1 on PA19 (TX) and PA18 (RX) through the onboard USB-UART at 1000000 baud. The profile supplies these settings for the [`console`](logging.md#uart-console) component. Both pads also carry SWDIO and SWCLK, so a debugger that uses SWD loses its connection when the console opens. The console is not tested on Nano.
- The [Nano profile](../components/boards/nano/board.yaml) names logical outputs `probe` (0) and `aux` (1). Link [`//components/boards/nano:output`](../components/boards/nano/output.c) to route those GPIO1 outputs to PA41 (header position 5) and PA42 (position 3).

The Nano profile uses SRAM. The SF32LB52JUD6 package provides MPI1 PSRAM, and this board profile has no bootable NOR mapping. The [Nano A128R16 partition table fixture](../tests/fixtures/ptab/sf32lb52-nano_a128r16.yaml) describes a different storage path where the application is copied from MPI2 NAND into MPI1 PSRAM for execution.

The [analog](../examples/nano_analog/), [timekeeping](../examples/nano_timekeeping/), [identity](../examples/nano_identity/) and [EXTDMA](../examples/nano_extdma/) examples run from SRAM without external peripherals. The timekeeping example relies on a running low-frequency clock. It leaves the calendar unchanged.

#### Nano SHT30

Connect SCL to PA41 (header position 5), SDA to PA42 (position 3) and ADDR to ground for address `0x44`. Use a common ground and compatible supply and pull-up levels. For ADDR high, set `.address = 0x45` in [`main.c`](../examples/nano_sht30/main.c). Leave the Nano `probe` and `aux` outputs unopened while I²C1 uses these pads.

The [application](../examples/nano_sht30/BUILD.bazel) links `@sifli_sdk//components/boards/nano:i2c` and `@sifli_sdk//components/sht30`. It calls [`sf_nano_i2c_open(&bus)`](../components/boards/nano/i2c.h) to open I²C1 at 100 kHz, takes one measurement and closes the bus. The [presets](../examples/nano_sht30/configs/) select a runtime for the same C application.

```sh
sdk.py build nano_sht30 --preset baremetal
sdk.py build nano_sht30 --preset freertos
sdk.py build nano_sht30 --preset rtx5
```

The default runtime is bare-metal. Load the application ELF into SRAM with a debugger and run it to completion. No console is required. Check `sf_exit_status` first. On success (`0`), divide `sample.temperature_mc` and `sample.humidity_milli_pct` by 1000 to obtain °C and %RH. The application returns the [driver error code](../components/driver/error.h) on failure.

The [interrupt example](../examples/nano_i2c_async/main.c) uses the same wiring, address and result variables. Run `sdk.py build nano_i2c_async` to build it. The application owns I²C1 exclusively, enforces a timeout and decodes the response outside the interrupt.

### `lab` — Virtual Arm MPS2-AN505 (QEMU)

- **SoC**: `mps2_an505` (Cortex-M33 `main` core, `aapcs_vfp`, 20 MHz).
- **Runtimes**: `freertos`, `baremetal`, `rtx5`. Capability: `text_log`.
- **Memory**: `ssram0` (4 MiB at `0x10000000`) and `ssram1` (2 MiB at `0x38000000`).
- **Named Bindings**: Virtual output pins `probe` (`P0`), `aux` (`P1`), and `ready` (`P2`).
- Link [`//components/boards/lab:runner`](../components/boards/lab/runner.c) for RAM-backed output latches and Arm semihosting logs and exit status under QEMU.

---

## SiliconSchema Chip Database (`//components/silicon_schema`)

`components/silicon_schema` integrates the machine-readable [SiliconSchema](https://github.com/OpenSiFli/SiliconSchema) database (`components/silicon_schema/upstream`) together with local chip errata (`components/silicon_schema/errata/`).

### Capabilities

- **Bazel Series Targets**: `//components/silicon_schema:SF32LB52x`, `:SF32LB52_X`, `:SF32LB56x`, `:SF32LB57x`, and `:SF32LB58x` merge upstream chip definitions, common schemas, and errata into validated `series.yaml` artifacts.
- **Schema Validation (`model.py`)**: Validates `chip-series`, `ram-config`, `mpi-config`, and `sdmmc-config` definitions against Draft 2020-12 JSON Schemas.
- The [SiliconSchema model](../components/silicon_schema/model.py) expands direct functions, PINR routing, matrix routes and LCDC mux modes. The [Pinmux generator](../components/pinmux/generate.py) uses the route alternatives and local errata to generate C signal and pad definitions. Package checks cover exposed PA and PB pads. Internal SiP pads such as SA02 can also carry signals inside the package.
- The [SF32LB57 errata](../components/silicon_schema/errata/sf32lb57.yaml) apply the QFN80L 3.3 V assignments to SF32LB57GYD7N6 and SF32LB57EYBBN6. This includes PA51 on pin 40 for DPI VSYNC, following figure 1-3-4 of the [hardware design guide](https://wiki.sifli.com/en/hardware/SF32LB57x-HW-Application.html). The guide does not name SF32LB57EYBBN6. Its PA51 is tested as the panel chip select on Mosaico.
- The [SF32LB52 errata](../components/silicon_schema/errata/sf32lb52.yaml) add the 24 KiB LPSYS RAM, which the default partition table reserves for the LCPU.
- The resolver uses the chosen variant to resolve memory sources such as `hpsys_ram`, `lpsys_ram`, `mpi1` and `mpi2`.
- **CLI Inspection**:

```sh
# Validate all chip series databases
sdk.py silicon

# Inspect a specific chip series and part number
sdk.py silicon SF32LB57x --part SF32LB57GYD7N6
sdk.py silicon SF32LB57x --part SF32LB57GYD7N6 --json
```

---

## Low-Level Register Library (`//components/ll`)

`//components/ll` provides header-only `static inline` register accessors and hardware peripheral register definitions selected automatically by target platform:

| Target Platform | Coverage |
| --- | --- |
| `sf32lb52x` (`hcpu`) | 33 `ll_*.h` peripheral headers + 28 `regs/*.h` definitions (`aes`, `atim`, `audcodec`, `audprc`, `btim`, `crc`, `dmac`, `efuse`, `extdma`, `ezip`, `gpadc`, `gpio`, `gpio_ex`, `gptim`, `hpsys_aon`, `hpsys_cfg`, `i2c`, `i2s`, `lcdc`, `lptim`, `mpi`, `pdm`, `pinmux`, `pmuc`, `ptc`, `rcc`, `rng`, `rtc`, `sdmmc`, `spi`, `tsen`, `usart`, `wdt`) |
| `sf32lb57x` (`hcpu` & `lcpu`) | 31 `ll_*.h` peripheral headers + 36 `regs/*.h` definitions (no `extdma` and `tsen`, adds `gpdma`, `bt_mac`, `bt_phy`, `bt_rfc`, `lpsys_aon`, `lpsys_cfg`, `lpsys_rcc`, `mailbox1`, `mailbox2`, `patch`, `ptm`, `ATIM2`, `MPI3`, `SDMMC2`, `I2S2`, `PDM2`) |
| `sf32lb58x` (`hcpu` & `lcpu`) | 28 `ll_*.h` peripheral headers + 42 `regs/*.h` definitions (adds `ll_dsi.h`, `ll_epic.h`, `ll_sdhci.h`, `MPI1`–`MPI4`, `DMAC1`/`DMAC2`, `EXTDMA`, `EZIP`, `LCDC1`, `USBC`) |
| `common/` | Shared inline helpers for `btim`, `cmsis_utils`, `crc`, `gpt`, `lptim`, and `usart` |

All public `ll_*.h` headers are cross-compiled together with `-Werror` across `sf32lb52x` HCPU, `sf32lb57x` HCPU, `sf32lb57x` LCPU, `sf32lb58x` HCPU, and `sf32lb58x` LCPU by `//tests:ll_test`.

---

## CMSIS-Core & Interrupt Tables (`//components/cmsis`)

`//components/cmsis` wraps the [project's CMSIS source](build-and-configuration.md#third-party-sources) (`@cmsis_core`, version **6.4.0** by default). The [CMSIS BUILD file](../components/cmsis/cmsis.BUILD.bazel) also exposes the RTOS2 headers and SysTick source for RTX5 and the semihost interface for QEMU. The SDK supplies two device headers.

- `components/cmsis/cm33.h`: Configures `core_cm33.h` (and `armv7m_cachel1.h` on targets with `SF_CM33_ICACHE`/`SF_CM33_DCACHE`, covering `sf32lb52x` HCPU, `sf32lb57x` HCPU, and `sf32lb58x` HCPU/LCPU) with per-target feature defines (`SF_CM33_REV`, `SF_CM33_FPU`, `SF_CM33_SAU`, `SF_CM33_ICACHE`, `SF_CM33_DCACHE`), `__VTOR_PRESENT=1`, `__NVIC_PRIO_BITS=3`, `__MPU_PRESENT=1`, `__DSP_PRESENT=1`, and `SystemCoreClock`, which reads the [present HCLK](clock.md#read-a-clock).
- `components/cmsis/device_irqs.h`: X-macro IRQ tables (`SF_IRQ`, `SF_UNUSED_IRQS`) covering external IRQs `0..239` for `SF32LB52X` HCPU, `SF32LB57X` HCPU, `SF32LB57X` LCPU, `SF32LB58X` HCPU, `SF32LB58X` LCPU, and `mps2_an505`.

---

## SF32LB57-LCD BSP libraries and ownership

Use the [SF32LB57-LCD targets](../components/boards/sf32lb57-lcd/BUILD.bazel) from a standalone project with labels such as `@sifli_sdk//components/boards/sf32lb57-lcd:i2c`. Each open function returns `sf_err_t`. Check for `SF_OK` before using a returned handle or chip-select callback.

| Library | Open call | Ownership and wiring |
| --- | --- | --- |
| [`:console`](../components/boards/sf32lb57-lcd/console.h) | `sf32lb57_lcd_console_open(&uart)` | The caller owns an `sf_uart_handle_t` for ROM-configured USART1 at 1 Mbaud, 8N1 (PA18 RX, PA19 TX). Call `sf_uart_close(uart)` after all users stop. |
| [`:i2c`](../components/boards/sf32lb57-lcd/i2c.h) | `sf32lb57_lcd_i2c_open(&bus)` | The caller owns an `sf_i2c_bus_handle_t` for I²C1 at 100 kHz (PA22 SCL, PA23 SDA). Open once. Stop all clients before `sf_i2c_close(bus)`. |
| [`:spi`](../components/boards/sf32lb57-lcd/spi.h) | `sf32lb57_lcd_spi_cs_open(&cs, SF_PA29, &device.cs)` then `sf32lb57_lcd_spi_pins_open(&pins)` | The caller owns both state objects. SPI1 uses PA28 for SCLK, PA24 for MOSI and PA25 for MISO. Use PA29 or PA30 for an active-low chip select. See [external SPI setup and teardown](drivers.md#external-spi-on-sf32lb57-lcd). |
| [`:rgb`](../components/boards/sf32lb57-lcd/rgb.h) | `sf32lb57_lcd_rgb_open(bus, &rgb)` | RGB borrows the bus and owns the selected P1.1–P1.3 outputs on the shared AW9523 at `0x59`. The caller owns the `sf32lb57_lcd_rgb_handle_t`. Call `sf32lb57_lcd_rgb_close(rgb)` to restore the affected outputs before closing the bus. |
| [`:pdm`](../components/boards/sf32lb57-lcd/pdm.h) | `sf32lb57_lcd_pdm_open(bus, &config, &mic)` | [Digital microphone option](audio.md#sf32lb57-lcd-microphone) on PA55 data and PA56 clock. Borrows I²C1 for AW9523 P0.4. Initialize `mic` to `NULL`. If open leaves a handle, call `sf32lb57_lcd_pdm_close(mic)` and retain the bus until close succeeds. |
| [`:sdcard`](../components/boards/sf32lb57-lcd/sdcard.h) | `sf32lb57_lcd_sdcard_open(&card)` | [One-bit SDMMC1](peripherals.md#sd-memory-cards) on PA08 CLK, PA09 CMD and PA10 DAT0. Supply card power before opening. Call `sf32lb57_lcd_sdcard_close(card)` to restore the pads. |
| [`:qspi`](../components/boards/sf32lb57-lcd/qspi.h) | `sf32lb57_lcd_qspi_open(bus, &panel)` | Borrows I²C1 for P1.7 reset and returns an `sf_co5300_handle_t`. Borrow the [transfer view](display.md#qspi-with-co5300) with `sf_co5300_display(panel)`. Drain the last transfer before `sf32lb57_lcd_qspi_close(panel)`. |
| [`:dpi`](../components/boards/sf32lb57-lcd/dpi.h) | `sf32lb57_lcd_dpi_open(bus, front, back, bytes, &panel)` | Borrows I²C1 and one or two RGB565 frames. Pass `NULL` for a single live frame. The size is per frame. Keep all resources alive until `sf32lb57_lcd_dpi_close(panel)` succeeds. |

The [`:psram` library](../components/boards/sf32lb57-lcd/psram.c) supplies [early power and pad setup](runtime-and-memory.md#external-psram-componentspsram) to the standard entry when the image uses PSRAM.

I²C bus creation leaves the bus idle. The RGB open call probes the expander. Its P1.1, P1.2 and P1.3 outputs drive the active-low red, green and blue LEDs. `sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true)` turns green on. `sf32lb57_lcd_rgb_read(rgb, SF32LB57_LCD_GREEN, &on)` checks the output latch against the physical pin and returns the logical state. A single owner serializes setup and teardown. Stop users before removing their handles. A failed RGB close retains the handle so the owner can retry cleanup.

The [standalone RGB example](../examples/sf32lb57_lcd_rgb/main.c) opens I²C and RGB from `sf_app_main()`, lights the green LED for 500 ms, restores the expander and closes the bus. Build with `sdk.py build sf32lb57_lcd_rgb --mode sram` and load its ELF with a debugger to run without a UART handshake. The [RGB](../examples/sf32lb57_lcd_rgb/BUILD.bazel) and [SHT30](../examples/sf32lb57_lcd_sht30/BUILD.bazel) applications share the same `product.yaml` settings and select their drivers through Bazel dependencies.

### Host runners

The default [`app_entry`](../components/app_entry/entry.c) runs the application, records its return value in `sf_exit_status` and waits for interrupts. [Runner hooks](../components/app_entry/runner.h) let explicitly linked libraries perform startup and cleanup for a host protocol.

For a supported single-HCPU SRAM layout, `sdk.py run --mode sram --port DEVICE` uses a UART handshake and a completion marker. Link `@sifli_sdk//components/boards/sf32lb57-lcd:runner` to provide them. The runner owns USART1. Borrow the handle from [`sf32lb57_lcd_runner_console()`](../components/boards/sf32lb57-lcd/runner.h) and leave it open through the final status report. The XIP path emits the startup banner without the RAM handshake. The [blink application](../examples/sf32lb57_lcd/BUILD.bazel) links `:blink_runner` for additional I²C and RGB setup and LED restoration. Link only one runner per image. Use `:console` alone if the application manages its own UART lifecycle and runs without the host protocol.

### Attach an SHT30 to the same bus

For the [SF32LB57-LCD SHT30 example](../examples/sf32lb57_lcd_sht30/), connect the module's SCL to PA22 and SDA to PA23 on the shared I²C1 bus, with a common ground and compatible supply and pull-up levels. Check signal access on your board revision. The [SHT3x-DIS datasheet](https://admin.sensirion.com/media/documents/213E6A3B/63A5A569/Datasheet_SHT3x_DIS.pdf#page=9) specifies the unshifted address `0x44` for ADDR low and `0x45` for ADDR high. Set that address in [`main.c`](../examples/sf32lb57_lcd_sht30/main.c). Reserve `0x59` for the soldered AW9523 even when using the sensor alone.

```sh
export PORT=/dev/cu.wchusbserialXXXXXXXX
sdk.py init ../my_sensor --example sf32lb57_lcd_sht30
sdk.py build ../my_sensor --mode sram
sdk.py run ../my_sensor --mode sram --port "$PORT"
```

The [application target](../examples/sf32lb57_lcd_sht30/BUILD.bazel) links `:i2c`, `:runner` and the [SDK sensor driver](../components/sht30/). The product file selects the SF32LB57-LCD board and application components. The application opens I²C1, creates a device value and takes one sample.

```c
#include "components/boards/sf32lb57-lcd/i2c.h"
#include "components/sht30/sht30.h"

sf_err_t measure_once(sht30_sample_t *sample)
{
    sf_i2c_bus_handle_t bus;
    sf_err_t err = sf32lb57_lcd_i2c_open(&bus);
    if (err != SF_OK) {
        return err;
    }
    const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
    err = sht30_measure(&sensor, sample);
    sf_err_t closed = sf_i2c_close(bus);
    return err == SF_OK ? closed : err;
}
```

The driver leaves the bus free during conversion and verifies both CRCs before updating the sample. The caller closes the bus even if the measurement fails.

A successful run prints one sample such as `T=25.000 C  RH=60.000 %` followed by `SF32LB57-LCD PASS`. If the measurement reports `SHT30 NACK`, check that the sensor is powered and that the configured address matches the ADDR connection.

To exercise both clients without hardware, run `bazel test //tests:sf32lb57_lcd_shared_bus_test` from the SDK root. The [host test](../tests/sf32lb57_lcd_shared_bus_test.c) drives the RGB LED during a sensor conversion and checks rate changes, missing sensors, CRC errors and recovery after an expander restore failure.

---

## Clocks (`//components/clock`)

HCLK starts at the handoff clock of the core, 48 MHz on the HCPUs. Applications of SF32LB52, SF32LB57 and SF32LB58 change it at run time with `sf_clock_set_hclk()`. See [Clocks](clock.md) for the rates, the behavior of the drivers and the steps for another chip.
