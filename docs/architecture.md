# Architecture

Each `product.yaml` selects a hardware target using exactly one of `part` or `board` and describes one or more firmware images. Each image builds with its own Bazel platform transition. The image's dependencies determine which board support libraries and test runners it links.

---

## Layered Component Architecture

```mermaid
flowchart TB
    App["Application"]
    Services["Services<br/>log, memory, Bluetooth, pulse"]
    Entry["Standard application entry"]
    Runner["Optional runner"]
    BSP["Board helpers<br/>console, I²C, SPI, RGB, outputs, PSRAM"]
    Pinmux["Pinmux<br/>pad routing and electrical settings"]
    Drivers["Typed drivers<br/>dma, i2c_master, spi_master, uart_driver, aw9523"]
    Runtime["Runtime and mutexes"]
    Silicon["SoC adapters, CMSIS and LL"]

    Entry --> Runtime
    Entry -. optional hooks .-> Runner
    Entry -. PSRAM setup .-> BSP
    Runner --> BSP
    App --> Services
    App -. optional .-> BSP
    App --> Drivers
    Services --> Drivers
    App -. direct wiring .-> Pinmux
    BSP --> Pinmux
    Pinmux --> Silicon
    BSP --> Drivers
    Drivers --> Runtime
    Drivers --> Silicon
```

### Hardware information and ownership

| Source | Responsibility |
| --- | --- |
| [SiliconSchema](../components/silicon_schema/) | Exact part, bonded pads, pin multiplexing, memory capacities and address views. |
| [SoC profile](../components/soc/sf32lb57x/platform.yaml) | Supported cores, ABI and runtimes, clock at handoff, memory windows, ROM reservations and shared resource bindings. |
| Optional [board profile](../components/boards/sf32lb57-lcd/board.yaml) | Part selection, board capabilities, qualified memory settings and aliases for use in component claims. |
| [Product](../examples/sf32lb57_lcd_spi/product.yaml) and component contracts | Image cores and runtimes, enabled component instances, the resources they claim across images and the controllers opened in C. |
| [Boot resolver](../tools/boot.py) | Mode selection, SRAM window allocation or NOR partition bindings, and the generated BL2 image in XIP mode. |
| [Pinmux](pinmux.md) | Validates each requested pad and signal for the selected part and applies pad settings. |
| [BSP libraries](../components/boards/sf32lb57-lcd/BUILD.bazel) and application C code | Choose wiring, configure controllers, probe devices and manage handle lifetimes. |

The planner checks declared resources before compilation. For example, [`sf32lb57_lcd_spi`](../examples/sf32lb57_lcd_spi/) claims SPI1 and two DMA channels. Its [Bazel dependencies](../examples/sf32lb57_lcd_spi/BUILD.bazel) include a serial runner that opens USART1, so the product lists `uart1` under [`peripherals`](build-and-configuration.md#controllers-opened-in-c). With this list, the packer also rejects the linked image if it contains the driver of a controller without an owner. The application uses internal loopback by default. It can also call the SF32LB57-LCD SPI helpers to connect external pads. The plan cannot infer pad selection from C. The application coordinates physical wiring across drivers and images.

The driver layer separates controller operations in `port.h` from silicon-specific implementations. Core driver tests use host ports and POSIX mutexes. A BSP calls the same typed APIs as application code and can pass handles to reusable drivers.

---

## Component Patterns

Each component lives in `components/<name>/` in the SDK or a standalone application workspace. Local component names must be distinct from SDK component names. A component can supply both host tools and firmware code, as FTAB does with its Python generator and C reader.

| Pattern | Files | Role | Examples |
| --- | --- | --- | --- |
| **Build Tool** | `BUILD.bazel`, Python sources and `defs.bzl` | Resolves a layout, generates artifacts or packages a product on the host. | `ptab`, `ftab`, `nor` |
| **Plain Bazel Library** | `BUILD.bazel` + sources/headers | Reusable C library included through Bazel `deps` or selected as an image component. | `cmsis`, `ll`, `pinmux`, `delay`, `driver`, `i2c_master`, `uart_driver`, `log`, `aw9523`, `runtime` |
| **Configurable Component** | `BUILD.bazel` + `component.yaml` (+ optional `bindings.bzl`) | Supports one or more named instances per image with JSON Schema validation, CEL expressions, Bazel feature flags, resource claims, and generated C tables. | `pulse`, `dma`, `spi_master`, `memory`, `mpu`, `psram`, `coremark`, `bluetooth`, `ble_host` |
| **Configuration-Only Contract** | `component.yaml` only | Validates parameters for another component’s bindings or claims a resource without creating a library target. | `gpio_out`, `spi_device` |
| **Image-Contributing (`link`) Component** | `BUILD.bazel` + `component.yaml` (`link:`) | Supplies image-level build roles: entry source (`link.entry`), linker script template (`link.layout`), ROM service binding (`link.rom`), or sorted linker section registries (`rom_lists` / `ram_lists`). | `startup`, `app_entry`, `bootloader`, `ble_controller`, `ble_host` |

---

## Multi-Image Build Pipeline

The application declares its images, cores, runtimes and components in `product.yaml`. The [boot mode](build-and-configuration.md#select-the-boot-mode) determines the execution addresses and output format. An SF32LB57-LCD application can use one set of sources and dependencies for both a NOR boot set and an SRAM bundle.

```mermaid
flowchart LR
    YAML["product.yaml + SoC platform.yaml<br/>optional board profile, preset and boot layout<br/>component contracts and SiliconSchema"]
    Plan["configure_product repo rule<br/>(tools/emit.py -> @plan//:plan.bzl)"]
    Gen["Per-Image Code & Linker Gen<br/>(<prefix>.c, <prefix>.ld, <prefix>_platform)"]
    Trans["Bazel Transition (_configure)<br/>platforms + //bazel:part<br/>//components/runtime:backend + //bazel:features<br/>per-image configuration targets"]
    Link["Standard rules_cc cc_binary<br/>(GCC 14.2.1 or ATfE Clang 23.1.0 + Picolibc)"]
    Pack["Artifact Packing & Verification<br/>(ELF check, .bin, ftab.bin, flash.json / firmware.bin)"]

    Mode["Board default or --mode"] --> Plan
    YAML --> Plan --> Gen --> Trans --> Link --> Pack
```

### How Each Stage Works

1. The `configure_product` repository rule in [`bazel/plan.bzl`](../bazel/plan.bzl) runs `tools/emit.py` with the locked Python environment. The resolver combines the SoC profile and optional board data, resolves the exact part for physical targets, and validates configuration, memory allocations and resource claims. It emits `@<plan>//:plan.bzl` and `@<plan>//:plan.json`. Bazel watches the inputs for changes.
   - In SRAM mode the resolver assigns each independent image its core's code and RAM windows and a slot in the bundle. A project can supply [`sram.yaml`](build-and-configuration.md#optional-sram-layout-sramyaml) for a custom layout.
   - In XIP mode the resolver adds the bare-metal BL2 image. The [PTAB resolver](../components/ptab/resolve.py) applies chip defaults and project overlays to the [board partition table](../components/boards/sf32lb57-lcd/ptab.yaml). The [NOR profile](../components/nor/layout.py) binds images and assigns SRAM lifetimes. Both the linker and the FTAB generator use this layout.
2. [`firmware_application()`](../bazel/application.bzl) selects the packaging rules for the resolved mode. [`firmware_images()`](../bazel/product.bzl) requires exactly one linker layout and one entry per image. A bare-metal image can supply a custom `firmware_image(entry = ...)`.
   - The build expands the linker template with code and RAM bounds and linker section registries.
   - `firmware_image()` includes console, fault, memory, MPU and PSRAM bindings. Images with `dma` or `memory` also get DMA grants. Each generated `<prefix>.c` includes the selected typed bindings. Every image links the [clock driver](clock.md) of its core.
   - [`image_platform()`](../bazel/constraints.bzl) adds SoC, core and ABI constraints to the processor's base platform. Only board products add a [board constraint](../components/boards/BUILD.bazel). XIP images add `//components/memory:xip`.
3. The `_image` rule sets `--platforms`, `//bazel:part`, `//components/runtime:backend` and `//bazel:features` for the image. The exact part selects the pinmux package data even when the product omits `board`. The same transition applies the image's [configuration targets](build-and-configuration.md#image--product-rules), so FreeRTOS, RTX5 and LVGL consumers use the same native headers as the corresponding libraries in that image. Standard `rules_cc` targets compile and link the application, selected libraries, entry and startup code under these settings.
4. The host tools verify each ELF and package the firmware.
   - `tools/pack.py` inspects every ELF binary (`pyelftools`) to verify ARM machine type, soft/hard float ABI flags, non-overlapping `PT_LOAD` segments, no `W|X` segments, RAM/code bounds, Cortex-M vector table alignment, initial stack pointer, and Thumb reset vector.
   - RAM and virtual products emit a fixed-slot `firmware.bin` bundle and `firmware.manifest.json`.
   - The [FTAB generator](../components/ftab/generate.py) validates the bootloader and application binaries against the resolved partitions and serializes the ROM table. The C reader in BL2 shares the [format definition](../components/ftab/format.py).
   - The [NOR product rules](../components/nor/defs.bzl) assemble `ftab.bin`, `bootloader.bin` and `app.bin`. The [manifest generator](../components/nor/manifest.py) checks any embedded LCPU payload byte-for-byte inside `app.bin` and writes `flash.json`.
5. After a successful Bazel build, `sdk.py build` copies the final files to the [firmware output directory](build-and-configuration.md#firmware-output-directory) beside the project's `product.yaml` or to the path selected with `-B`. Bazel retains the intermediate files in [`.sdk/bazel/` at the workspace root](build-and-configuration.md#workspace-cache-and-cleanup). Hardware programming runs separately through `sdk.py flash` or `sdk.py lab-agent`.

---

## Boot-to-Application Lifecycle

The standard path pairs `components/startup` with `components/app_entry`. It works with a concrete part or a board. A runner is an optional library that supplies the [entry hooks](../components/app_entry/runner.h).

```mermaid
sequenceDiagram
    participant ROM as ROM / Debugger / BL2
    participant Startup as startup_cm33.c
    participant Entry as app_entry/entry.c
    participant Runner as Optional runner
    participant RT as runtime (FreeRTOS / RTX5 / Bare-metal)
    participant App as sf_app_main()

    ROM->>Startup: Jump to Reset_Handler
    Startup->>Startup: Disable IRQs, set PSP, MSPLIM, PSPLIM
    Startup->>Startup: SystemInit() (VTOR, enable CP10/CP11 FPU, I-cache for XIP)
    Startup->>Startup: Copy .data, zero .bss (skip .heap), init Picolibc TLS
    Startup->>Entry: sf_prepare_memory()
    opt SF_CONFIGURE_CONSOLE
        Entry->>Entry: sf_console_open() (log, printf and fault output)
    end
    opt SF_CONFIGURE_PSRAM
        Entry->>Entry: sf_app_prepare_psram() (power and pad routing)
        Entry->>Entry: sf_psram_init()
    end
    opt SF_CONFIGURE_MPU
        Entry->>Entry: sf_mpu_init() (MPU + I/D-cache)
    end
    opt SF_CONFIGURE_MEMORY
        Entry->>Entry: sf_mem_init(sf_heap_regions, count)
    end
    Entry-->>Startup: Memory ready
    Startup->>Startup: Run static constructors
    Startup->>Entry: _start() -> sf_entry()
    opt Runner linked
        Entry->>Runner: sf_runner_start()
        Runner-->>Entry: Startup status
    end
    Entry->>RT: sf_runtime_start(run)
    RT->>App: Invoke sf_app_main() with IRQs enabled
    App-->>Entry: Application status
    opt Runner linked
        Entry->>Runner: sf_runner_finish(status)
        Runner-->>Entry: Final status or simulator exit
    end
    Entry->>Entry: Store sf_exit_status and halt
```

### Exit Status Codes

The default hooks return success at startup and preserve the application result on exit. A debugger can read `sf_exit_status` in RAM. Its initial value is `-1`. A [console](logging.md#uart-console) prints a startup failure as `startup failed, status N`. The exit hook also runs on early initialization failures, so a runner must tolerate a partially initialized system. The Lab runner exits QEMU through semihosting and reports a [fault](runtime-and-memory.md#fault-records-componentsfault) as `3`. Other images leave `sf_exit_status` at `-1` after a fault. With `action: reset`, a startup failure stores its code and then raises a fault.

| Stage | Exit code on failure |
| --- | --- |
| SF32LB57-LCD runner console handoff or Lab startup check | `2` |
| SF32LB57-LCD blink runner I²C setup | `3` |
| SF32LB57-LCD blink runner expander probe | `4` |
| SF32LB57-LCD blink runner expander restore | `5` |
| `sf_mem_init()` | `7` |
| `sf_app_prepare_psram()` or `sf_psram_init()` | `8` |
| `sf_mpu_init()` | `9` |
| Application | Return value of `sf_app_main()`, with `0` indicating success |

[`examples/minimal`](../examples/minimal/) selects `part: sf32lb57gyd7n6` and uses the standard entry without a runner. [`examples/direct`](../examples/direct/) selects `part: sf32lb52jud6`, implements `_Noreturn void sf_entry(void)` and drives PA41 directly. A custom entry controls its own termination and can expose its own result, such as `probe_result` in `direct`.
