# Build & Configuration

SiFli SDK Next combines a strict declarative YAML configuration system, Starlark Bazel build rules, and an extensible Python CLI (`sdk.py`).

---

## Project and target selection

The **project** identifies the application and its `product.yaml`. The **target** selects a board or exact chip part for all images in that project. For example, `sdk.py build minimal --target nano` builds the `minimal` application for the Nano board. `sdk.py build nano` builds the `nano` example.

### Find the project

`plan`, `menu`, `build`, `run`, `flash`, `set-target`, `ptab usage`, `ptab export`, `clean`, `fullclean` and `cache info` accept an optional product argument. An explicit example name or project directory takes priority.

Omit the argument or pass `.` to find the nearest `product.yaml`. The search starts in the working directory or the directory given by the global `-C` option and stops at the enclosing `MODULE.bazel`. This works inside SDK examples and standalone projects, including their subdirectories. At the SDK root, name a project for commands such as `build` and `clean`. Two commands also work on the workspace alone. [`cache info` and `fullclean`](#workspace-cache-and-cleanup) inspect or clear its Bazel state when you omit the project.

```sh
# From the SDK root
sdk.py build minimal freertos
sdk.py -C examples/minimal build
sdk.py -C examples/freertos/configs plan --preset debug

# Create and build a standalone project
sdk.py init ../my_project
cd ../my_project
sdk.py plan --json
sdk.py build
```

The `ptab` commands can also read a table directly with `--file PATH`. Omit the product, `--preset` and `--mode` when reading a file. Hardware commands retain their port and runner requirements. See [Flash and Boot](flash-and-boot.md) for the supported operations.

### Select a board or part

```sh
# From the SDK root, select a board for the minimal project
sdk.py set-target nano minimal
cd examples/minimal
sdk.py plan --json
sdk.py build
sdk.py plan --target SF32LB52JUD6 --json
sdk.py build --target sf32lb57-lcd
sdk.py build                 # Uses the saved Nano selection
sdk.py set-target --reset
```

The CLI resolves the target in the following order, using the first available value.

1. `--target TARGET` on `plan` or `build` applies to that invocation only. A multi-project build uses the override for every named project.
2. `sdk.py set-target TARGET [PRODUCT]` stores a local selection next to that project's `product.yaml`. `sdk.py set-target --reset [PRODUCT]` removes it.
3. The `board` or `part` field in `product.yaml` supplies the shared default.

Boards come from the SDK or from `components/boards/<name>/` beside the project's `product.yaml`. Both share one namespace and a name defined in both places is an error. Follow [Authoring a project board](#authoring-a-project-board) to describe your own hardware.

Board names and exact part numbers accept either case. `set-target` validates the plan before writing one lowercase name to the untracked `.sdk-target` file. A failed validation preserves the previous selection. The CLI rejects symlinks for `.sdk-target`. If the file is invalid, run `sdk.py set-target --reset` to remove it or `sdk.py set-target TARGET` to replace it. `sdk.py init` skips this file when copying an example.

`menu`, `run`, `flash` and the project forms of `ptab usage` and `ptab export` follow the saved selection. Check `sdk.py plan --json` before programming a board. Direct Bazel builds and automated test suites use the manifest default unless configured separately.

The selected board or part determines the available boot modes and memory layout. Switching targets leaves `product.yaml`, BSP dependencies, wiring and the application's choice of core unchanged. The resolver checks the image layout and board resources before saving. For example, a part alone cannot supply a board's NOR partition table. Bazel checks dependency compatibility at build time. It rejects `sdk.py build sf32lb57_lcd_sht30 --target nano` because that application links the SF32LB57-LCD I²C BSP. Review the application's C code for board-specific assumptions. See [Hardware & Silicon](hardware-and-silicon.md#choose-a-part-or-a-board).

`--preset` selects configuration independently of the hardware target. The resolver uses the selected board's defaults when applying the layers below.

### Select the boot mode

The target selects the hardware. The **boot mode** selects where the application executes. The resolver chooses the default after applying the [target selection](#select-a-board-or-part). The same application can build for two modes without edits to its C code, `product.yaml` or `BUILD.bazel`.

| Target or image topology | Default | Available modes |
| --- | --- | --- |
| SF32LB57-LCD, SF32LB52-LCD or Mosaico application, including [LVGL](display.md#sf32lb57-lcd-examples) | `xip` | `xip`, `sram` |
| Application for an SF32LB57 [project board](#authoring-a-project-board) that declares `nor` | `xip` | `xip`, `sram` |
| `lab`, `nano` or an exact part number | `sram` | `sram` |
| [Independent HCPU and LCPU images](../examples/dual/product.yaml) | `sram` | `sram` |
| [Bluetooth ROM extension embedded in the app](bluetooth.md#build-time-embedding) | `xip` | `xip` |

XIP requires a board profile with bootable NOR, a partition table and a single independent HCPU image named `app`. For example, `sdk.py build minimal` uses SRAM for the declared SF32LB57GYD7N6 part. Selecting the SF32LB57-LCD board with `sdk.py build minimal --target sf32lb57-lcd` uses XIP on the same chip.

```sh
# In the SDK checkout
cd examples/sf32lb57_lcd_lvgl
sdk.py plan --json
sdk.py build                            # XIP files in build/
sdk.py plan --mode sram --json
sdk.py -B build/sram build --mode sram  # SRAM files in build/sram/
sdk.py flash --dry-run                  # Verify the default XIP set offline
cd ../..
```

`--mode xip` and `--mode sram` apply to one command. Neither changes the saved target or preset. In `sdk.py plan --json` and `firmware.plan.json`, `mode` identifies the product's boot mode. The per-image `xip` flag identifies which images execute directly from NOR. BL2 executes from SRAM even in an XIP product.

- `plan`, `menu` and `build` accept either mode when the product supports it. A multi-project build applies the requested mode to every selected project.
- `flash`, `ptab usage` and `ptab export` require XIP for product operations. Use `flash --dry-run` to verify the programming set without opening a device.
- On SF32LB57-LCD, Mosaico and other boards with one of their two chip IDs, `run --mode sram --port DEVICE` loads an application that links the [UART runner](flash-and-boot.md#how-the-ram-runner-works). XIP `run` checks installed firmware only for the Bluetooth and CoreMark examples. On `lab`, `run` starts QEMU.

### Select the build type

The **build type** selects the compiler's optimization level for every image, including BL2. `build`, `flash` and `run` accept `--build-type` for one command. It works with every target, boot mode, preset and toolchain.

| Build type | Optimization | Use |
| --- | --- | --- |
| `release` (default) | `-Os` | Smallest code for deployment |
| `debug` | `-Og` | Stepping through source in order and inspecting variables that `-Os` removes |

```sh
# From a project
sdk.py build
sdk.py -B build/debug build --build-type debug  # Keep the debug files separately
sdk.py flash --build-type debug --port "$PORT"
```

Both build types compile with `-g3`, so every ELF supports source-level debugging, address lookup and macro expansion. Debug sections stay in the ELF and occupy no flash or RAM. GCC generates the same code with and without them. Clang can choose slightly different instructions in a few functions. The code size of the two build types differs because of the optimization level. For example, a debug build of `sf32lb57_lcd_lvgl` needs about 12% more code space with GCC. An image that exceeds its code region fails at link time with the overflow size. In that case, use XIP or enlarge the region in the [SRAM layout](#optional-sram-layout-sramyaml) or [partition table](flash-and-boot.md#partition-table-v3-ptabyaml). For example, the SRAM builds of `sf32lb57_lcd_lvgl` and `sf32lb57_lcd_lvgl_dpi` fit in debug with GCC and exceed their 256 KiB code region with ATfE.

A target's own `copts` follow these flags, so [CoreMark](flash-and-boot.md#coremark-benchmarking-componentscoremark) keeps its configured optimization level in both build types. The build type is independent of [presets](#project-presets) named `debug` or `release`, which change component settings only.

The debug information records source paths relative to Bazel's execution root. Pass that directory to GDB from the workspace root to resolve application, SDK and third-party sources. The Arm GCC package includes `arm-none-eabi-gdb` in its `bin` directory under the [shared installation](getting-started.md#what-the-installer-manages).

```sh
arm-none-eabi-gdb -d "$(bazel info execution_root)" build/debug/firmware_app.elf
```

Debug information can contain absolute build paths. On macOS these include a temporary Bazel directory, so the ELF and its `elf_sha256` in `firmware.manifest.json` can differ between otherwise identical builds. Run `arm-none-eabi-strip -g` on a copy of the ELF before sharing it outside your team.

### Firmware output directory

`sdk.py build` writes the [final firmware files](getting-started.md#build-outputs) to `build/` alongside each project's `product.yaml`. Launching the command from a subdirectory gives the same destination. This applies to SDK examples and standalone projects. A debugger can open `build/firmware_app.elf` directly.

Use the global option `-B PATH` or `--build-dir PATH` **before** the command to choose another destination for that invocation. Relative paths start at the working directory. With `-C DIR`, they start at `DIR`, even if the CLI finds the project in a parent directory. Absolute paths also work.

| Command from the SDK root | Final files appear in |
| --- | --- |
| `sdk.py build minimal` | `examples/minimal/build/` |
| `sdk.py -C examples/freertos/configs build` | `examples/freertos/build/` |
| `sdk.py -C examples/minimal -B build/nano build --target nano` | `examples/minimal/build/nano/` |
| `sdk.py --build-dir out/sf32lb57-lcd build minimal --target sf32lb57-lcd` | `out/sf32lb57-lcd/` |
| `sdk.py build minimal direct` | `examples/minimal/build/` and `examples/direct/build/` |
| `sdk.py -B out build minimal direct` | `out/minimal/` and `out/direct/` |

For a single project, `-B` selects the exact output directory. When one command builds several projects with `-B`, the CLI creates a subdirectory under that path for each project's directory name. If two projects have the same name, omit `-B` to use their own `build/` directories or run separate commands with distinct destinations.

Each destination holds the latest successful build sent there. Use separate `-B` paths to keep several targets, boot modes, build types, presets or toolchains side by side. Reusing a single directory for an SRAM build removes the previous XIP bootloader, flash table and programming manifest. The CLI prints the destination after copying the files. The SDK repository and projects created by `sdk.py init` ignore the default `build/` in Git. When copying an example, `sdk.py init` skips this directory and excludes firmware files identified by a build plan in a custom output directory.

Choose a dedicated directory outside `.sdk/` and Bazel's output tree. The CLI rejects project roots as destinations. Use a directory path free of symbolic links and junctions. Keep `firmware.plan.json` with the binaries so the CLI can identify the previous outputs. Rebuilding replaces these files and removes obsolete images while preserving unrelated files. If an unrelated file has the same name as a new output, the CLI reports the conflict. Choose an empty directory or move the conflicting file before retrying.

`sdk.py flash` (including `--dry-run`) and `sdk.py run` for QEMU or SRAM build the product and use the same output directory rules. Pass `-B` on each command that should use a custom directory. Checking an [installed NOR image](flash-and-boot.md#how-the-ram-runner-works) with `sdk.py run` skips the build.

The CLI copies regular files, including the linked ELFs. Direct `bazel build` commands, `sdk.py test` and `sdk.py verify` use Bazel outputs and leave the project's published files untouched.

### Editor support

`sdk.py build`, `flash` and `run` keep a [compilation database](https://clang.llvm.org/docs/JSONCompilationDatabase.html) for editors in `build/compile_commands.json` at the workspace root, next to `MODULE.bazel`. It lists the sources of the products in the last build, including the SDK, third-party libraries and generated files, with the flags of the image that compiles them. Where the application and the bootloader share a source, the flags of the application apply. A build that stops at a compile error updates the file as well.

- **clangd** finds the file by itself for all sources of the workspace. A standalone project uses SDK sources outside its own directory. Pass `--compile-commands-dir=${workspaceFolder}/build` to clangd, for example in the VS Code setting `clangd.arguments`, to keep the flags of the project when you follow a symbol into the SDK.
- **The C/C++ extension of VS Code** needs `"C_Cpp.default.compileCommands": "${workspaceFolder}/build/compile_commands.json"`.

The database points to the original sources, so an edit in the editor always changes the file that Bazel compiles. `-B` does not move it. Build all products of interest in one command to edit them together. Direct `bazel build` commands leave the database untouched.

### Workspace cache and cleanup

A **project** owns its published firmware. A **workspace** owns the Bazel state shared by its projects. Look for the enclosing `MODULE.bazel` to find the workspace root. The SDK examples share the SDK root. Each standalone application created by `sdk.py init` has its own workspace, even when it references the same SDK checkout.

Workspaces with matching toolchain versions and checksums share the [installed compilers and Picolibc](getting-started.md#what-the-installer-manages). Bazel creates links under `.sdk/bazel/external/` to the installation in `$SIFLI_SDK_TOOLS_PATH/next/toolchains/` (default `~/.sifli/next/toolchains/`). Run `./install.sh --dry-run` from the SDK root to inspect the paths. Add `--with-atfe` to include Clang.

| Location | Contents |
| --- | --- |
| `<project>/build/` or the directory selected by `-B` | Published firmware for the selected project |
| `<workspace>/build/compile_commands.json` | [Compilation database](#editor-support) of the last build |
| `<workspace>/.sdk/bazel/` | Bazel working files, intermediate outputs and incremental build state |
| `<workspace>/.sdk/bazel-bin` | Link to compiled outputs for the current configuration |
| `<workspace>/.sdk/bazel-out` | Link to all configurations, including per-image `.o` files under `<configuration>/bin/<package>/_objs/` |
| `<workspace>/.sdk/bazel-testlogs` | Link to Bazel test logs |
| `<workspace>/.sdk/bazel-<workspace>` | Link to the execution root |

`sdk.py` runs Bazel from the workspace root with explicit output paths. The global `-B` option selects the published firmware directory and leaves the workspace cache location unchanged.

Run native commands such as `bazel info bazel-bin` **from the workspace root**. Bazel resolves the relative startup path in [`.bazelrc`](../.bazelrc) against the directory where you invoke it. `sdk.py init` includes that file and [`.bazelignore`](../.bazelignore), which excludes the generated `.sdk/` tree from package discovery. If you maintain a standalone workspace, keep both files in sync with the SDK for the same native Bazel behavior. Ignore `/.sdk/` in Git.

Each image can have a separate Bazel configuration, so its object files can be in a different directory from the final firmware. For example, after building `sf32lb57_lcd_lvgl`, list that package's object files from the SDK root on macOS or Linux.

```sh
ls .sdk/bazel-out/*/bin/examples/sf32lb57_lcd_lvgl/_objs/*/*.o
```

From the SDK root, inspect the shared workspace or select a project by name or path.

```sh
sdk.py cache info
sdk.py cache info sf32lb57_lcd_lvgl --json
sdk.py cache info ../my_project
```

`cache info --json` reports the `workspace` path and two objects. `output_base` describes the local Bazel working directory. `repository_cache` describes the global Bazel download cache. Each object has a `path` and a `bytes` count. The count sums regular file sizes, skips symbolic links and counts hard-linked files once per directory tree. It excludes the shared toolchains and the installer's archive cache. During a Linux build the count skips Bazel's protected, empty sandbox helper directory.

| Command from the SDK root | What it removes |
| --- | --- |
| `sdk.py clean sf32lb57_lcd_lvgl` | Published files listed by the plan in `examples/sf32lb57_lcd_lvgl/build/` |
| `sdk.py -C examples/sf32lb57_lcd_lvgl -B build/sram clean` | Published files for the separate `build/sram/` output only |
| `sdk.py fullclean sf32lb57_lcd_lvgl` | The same files as `clean sf32lb57_lcd_lvgl` plus the SDK workspace's Bazel state, links and compilation database |
| `sdk.py fullclean` | Only the SDK workspace's Bazel state, links and compilation database, preserving every project's published firmware |

With a selected project, `clean` and `fullclean` use `firmware.plan.json` in the default or `-B` directory to identify the outputs. Other files and nested builds stay in place. Without a plan, the CLI leaves the directory contents untouched. An invalid plan raises an error. Both `cache info` and a workspace-only `fullclean` reject `-B`.

**`fullclean` affects every project sharing the selected workspace.** The command reports its scope and uses Bazel to stop the workspace server and remove its local state. The next build recreates that state and the toolchain links. Other projects keep their published firmware. Both cleanup commands preserve installed toolchains, global downloads and any Bazel output bases outside this workspace.

## Declarative Configuration Model

The resolver reads YAML configuration files through `tools/yaml_io.py`. It requires unique string keys and primitive container or scalar types, and rejects anchors and aliases. Schemas are validated against Draft 2020-12 JSON Schema (`tools/config.schema.json`) with network `$ref` resolution disabled.

### Configuration Precedence

The resolver applies the following layers in order. Later layers take precedence. Maps merge recursively and each scalar or list replaces the previous value.

1. **Component schema defaults** (`components/<name>/component.yaml`)
2. **Optional board defaults** (`components/boards/<board>/board.yaml` → `defaults:`)
3. **Preset defaults** (`configs/<name>.yaml` → `defaults:`)
4. **Application settings** (`product.yaml` → `images.<id>.components.<kind>.<instance>`)
5. **Preset instance overrides** (`configs/<name>.yaml` → `images.<id>.components.<kind>.<instance>`)

### Project Presets

Place each preset in `configs/<name>.yaml` next to the project's `product.yaml`. Names start with a lowercase letter and contain up to 63 lowercase letters, digits or underscores. The resolver reads only the selected file. Missing names and symlinks are rejected. `sdk.py init` copies the example's `configs/` directory when present.

The `plan`, `menu`, `build`, `run`, `flash`, `ptab usage` and `ptab export` commands accept `--preset NAME` when resolving a project. It selects a single preset for that command, overriding the optional top-level `preset: NAME` in `product.yaml`. With neither selection, the resolver skips both preset layers. When building several products together, each project supplies its own file with that name.

The [FreeRTOS debug preset](../examples/freertos/configs/debug.yaml) sets a default duty cycle for all pulse instances and changes only the heartbeat count.

```yaml
format: 1
defaults:
  pulse: {duty_percent: 25}
images:
  app:
    components:
      pulse:
        heartbeat: {cycles: 4}
```

A preset supplies `defaults`, `images` or both. Use `images.<id>.runtime` to select a supported runtime for one image. The application declares the target, images, cores, components and instances. The resolver derives the layout for the chosen boot mode. Presets can configure existing instances, including their `enabled` fields. Schema checks, CEL expressions and resource allocation use the effective settings.

```sh
# From a project created with sdk.py init using the default example
sdk.py plan --preset debug --json
sdk.py menu --preset debug --set app.pulse.heartbeat.cycles=6 --save
sdk.py run --preset debug
sdk.py build --preset release
```

The [release preset](../examples/freertos/configs/release.yaml) disables tracing on both outputs, removing `pulse.trace` from the image features. Preset names carry no compiler or optimization settings of their own. Use [`--build-type`](#select-the-build-type) to choose those.

### Product Manifest (`product.yaml`)

A product selects exactly one of `board` or `part` for all its images. The [SoC profile](../components/soc/sf32lb57x/platform.yaml) defines cores, handoff clocks, SRAM, reservations and shared resources. The [board profile](../components/boards/sf32lb57-lcd/board.yaml) adds the fitted part, capabilities, qualified storage and logical aliases. Bazel links BSP code only through explicit dependencies.

A [minimal application](../examples/minimal/) can start from an exact part. Part numbers accept either case. The resolver searches the SiliconSchema models supported by SDK platforms and rejects unknown or ambiguous matches.

```yaml
format: 1
part: sf32lb57gyd7n6
images:
  app:
    core: hcpu
    runtime: baremetal
    components:
      startup: {}
      app_entry: {}
```

In `sdk.py plan --json`, `board` is null for a part-only target. `board_constraint` holds the Bazel label of the selected board and sets `local` for a board supplied by the project. `silicon.installed_memory` describes the devices fitted inside the package. `silicon.memory` lists the regions exposed to the planner. Board-qualified memory clocks, PSRAM drivers and NOR partition tables require a board profile.

For an application with an [embedded Bluetooth controller](../examples/sf32lb57_lcd_gatt/product.yaml), declare the controller's relationship to the application.

```yaml
format: 1
board: sf32lb57-lcd
images:
  app:
    core: hcpu
    components:
      startup: {}
      app_entry: {}
      ble_host:
        peripheral: {local_name: SiFli-57-GATT}
  lcpu:
    core: lcpu
    runtime: baremetal
    embedded_in: app
    rom: bluetooth
    components:
      ble_controller: {}
```

The [boot resolver](../tools/boot.py) determines the additional images and layout for the [selected mode](#select-the-boot-mode). The image name `bootloader` is reserved.

- **SRAM** uses each core's `sram.code` and `sram.ram` from its SoC `platform.yaml`. The resolver places the code windows in consecutive bundle slots in image-name order. It derives the slot offsets, capacities and `bundle_size`.
- **XIP** adds the SDK's bare-metal `bootloader` image. The [board partition table and project overlays](flash-and-boot.md#project-overlays) supply the execution, storage and writable RAM windows for the application and bootloader.
- An embedded controller uses the SoC's `rom_services` layout. The host application contains the controller payload.

When an image omits `runtime`, the resolver checks the default `freertos` against the core's `runtimes` list in `platform.yaml`. SF32LB52 and SF32LB57 support `baremetal`, `freertos` and `rtx5` on the HCPU. The [Nano SHT30 product](../examples/nano_sht30/product.yaml) selects `baremetal` explicitly. Use `sdk.py build nano_sht30 --preset rtx5` to switch the same application to RTX5.

An image with `app_entry` also gets a [default heap](runtime-and-memory.md#default-heap) in its SRAM. Set `images.<id>.main_stack` to change the bytes reserved for the main stack. Add a [`console`](logging.md#uart-console) to see logs, `printf` and faults on a UART.

### Optional SRAM layout (`sram.yaml`)

An application can reserve specific code and data ranges by placing `sram.yaml` beside `product.yaml`. This file replaces the automatic SRAM layout for every independent image. Keep cores, runtimes and components in `product.yaml`. The layout file supplies only the bundle capacity and each image's slot, code and RAM ranges.

For a small SF32LB57 HCPU application named `app`, the following layout uses one 64 KiB bundle slot. The code window begins after the ROM scratch area. The resolver checks the memory ranges against the selected target.

```yaml
format: 1
bundle_size: 0x10000
images:
  app:
    slot: {offset: 0, size: 0x10000}
    code: {region: hp_sram, offset: 0x10000, size: 0x10000}
    ram: {region: hp_sram, offset: 0x20000, size: 0x10000}
```

Use `sdk.py plan --mode sram` to inspect the result. For multiple images, see the [LVGL test layout](../tests/fixtures/lvgl/sram.yaml). The resolver reads `sram.yaml` only in SRAM mode. XIP reads the [partition table and overlays](flash-and-boot.md#partition-table-v3-ptabyaml) instead.

### Component Contract (`component.yaml`)

Configurable and image-contributing components define a `component.yaml` (`format: 1`):

```yaml
format: 1
schema:
  $schema: https://json-schema.org/draft/2020-12/schema
  type: object
  additionalProperties: false
  required: [enabled, pin, period_ms, duty_percent, cycles, trace, rising_only]
  properties:
    enabled: {type: boolean, default: true, title: Enable instance}
    pin: {type: string, default: probe, pattern: '^[a-z][a-z0-9_]*$', title: Board output}
    period_ms: {type: integer, minimum: 2, maximum: 60000, default: 500, title: Period (ms)}
    duty_percent: {type: integer, minimum: 1, maximum: 99, default: 50, title: Duty cycle (%)}
    cycles: {type: integer, minimum: 1, maximum: 10000, default: 3, title: Pulse count}
    trace: {type: boolean, default: false, title: Trace edges}
    rising_only: {type: boolean, default: false, x-visible-if: cfg.trace, title: Trace rising edges only}
derive:
  - {name: high_ms, expr: 'cfg.period_ms * cfg.duty_percent / 100'}
  - {name: low_ms, expr: 'cfg.period_ms - derived.high_ms'}
checks:
  - assert: derived.high_ms > 0 && derived.low_ms > 0
    message: Both levels must last at least 1 ms
  - assert: '!cfg.trace || "text_log" in capabilities'
    message: The target core has no edge tracing backend
features:
  trace: cfg.trace
claims:
  output: {kind: pin, bind: cfg.pin}
```

#### Contract Sections

- **`schema`**: Draft 2020-12 object schema (`additionalProperties: false`). Properties support `default`, `title`, and `x-visible-if` (a CEL boolean controlling visibility in `sdk.py menu`).
- **`derive`**: Ordered list of `{name, expr}` CEL expressions exposed under `derived.<name>`.
- **`checks`**: List of `{assert, message}` CEL boolean assertions evaluated against `{image, core, runtime, xip, capabilities, cfg, derived}`.
- **`features`**: Map of `<feature>: <cel_bool>`. Any truthy result activates `<component>.<feature>` in Bazel's `//bazel:features` setting (for `select()` in `BUILD.bazel`).
- **`claims`** reserve resources of kind `pin`, `dma` or `peripheral`. The `bind` expression resolves a platform or board alias. An optional `when` expression guards the claim. For a physical pin binding that specifies `signal`, the claim must name the same signal. Disabled instances (`enabled: false`) skip claims and C binding generation while preserving their stored settings.
- **`link`**: Image-level metadata:
  - `target`: Bazel library target override (default `:<component_name>`).
  - `entry`: C source file providing the image entry (`entry.c`, `bootloader.c`, `lcpu.c`).
  - `layout`: Linker script template (`firmware.ld.tpl`, `patch.ld.tpl`).
  - `rom`: SoC `rom_services` key (`bluetooth`).
  - `rom_lists` / `ram_lists`: Linker section registries expanded into `SORT_BY_NAME(._<name>.static.*)`.

### Resource Ownership Checks (`tools/resources.py`)

Before any C file compiles, the resolver verifies:

- RAM ranges may overlap only across the `boot` and `application` lifetimes. The SoC profile can mark a reservation with `lifetime`. Unmarked ranges use `always`. The NOR binding assigns image lifetimes, and the planner checks storage, physical memory, per-core aliases and PSRAM devices.
- Components cannot claim resources reserved explicitly by a board in `fixed`.
- Each claimed alias exists in the combined SoC and board profile and is permitted on the image’s `core`. SiliconSchema checks any declared `signal` against the pad and package. At most one active instance can claim the underlying resource.

A `pin` claim on a logical output, such as SF32LB57-LCD `green`, reserves the output alias. Applications and BSPs link [`//components/pinmux`](pinmux.md) and configure physical pads directly in C. A route chosen in C needs no matching entry in `product.yaml` or `board.yaml`.

#### Controllers opened in C

List the controllers that an image's own C code opens in `images.<id>.peripherals`. Each entry is an alias of kind `peripheral` from the [SoC profile](../components/soc/sf32lb57x/platform.yaml), such as `uart1`, `i2c1` or `gpadc1`.

```yaml
images:
  app:
    core: hcpu
    peripherals: [uart1]
```

An entry appears under `owners` as `app.peripherals (uart1)` and conflicts with components, other images, ROM services and board reservations. List a controller here or select a component that claims it, never both.

The packer then checks the linked ELF of each image. An alias with a `symbol` names the driver descriptor of its controller, and the linker keeps the descriptor only when linked code refers to it. The build fails when an image links the descriptor of a controller that

- belongs to another image or a ROM service,
- is borrowed by a ROM service during startup, such as GPADC for [Bluetooth](bluetooth.md#soc-rom-service-declaration), unless the image lists it, or
- has no owner, if the image has a `peripherals` list. An empty list also turns on this check.

```text
app: links sf_uart_hw1, but peripheral:USART1 has no owner, declare uart1 in images.app.peripherals
```

`sdk.py plan --json` shows the rejected descriptors under `forbidden_symbols`. The SDK's second-stage bootloader is exempt because it finishes before the application starts.

The check has these limits:

- It shows that linked code can reach a controller, not that it does.
- It covers only aliases with a `symbol`. Pads, DMA leases, direct register access and LL calls are outside it. The timer and SDMMC drivers keep the descriptors of all their controllers, so those controllers have no alias. TSEN, CRC, RNG, eFuse and EXTDMA have no descriptor.
- It needs the ELF symbol table, so strip an ELF only after packing.

On SF32LB57-LCD, linking the console runner opens USART1 and leaves the I²C bus free. The [SHT30 example](../examples/sf32lb57_lcd_sht30/main.c) opens the bus and initializes a local `sf_i2c_device_t` with that bus and the sensor address. The application coordinates access to each sensor and keeps the bus open until its users finish.

---

## Inspecting and Editing Configuration

### `sdk.py plan`

Validate a product and inspect its resolved layout, clocks, active instances, memory spans, and resource owners:

```sh
sdk.py plan sf32lb57_lcd_psram
sdk.py plan sf32lb57_lcd_gatt --json
```

### `sdk.py menu`

Inspect or modify visible configuration fields (`<image>.runtime` and `<image>.<component>.<instance>.<field>`):

```sh
# List visible configuration values and their source layer
sdk.py menu bare

# Preview a change without touching product.yaml
sdk.py menu bare --set app.pulse.spare.enabled=true

# Persist command-line changes atomically (preserving YAML formatting and comments)
sdk.py menu bare --set app.pulse.heartbeat.period_ms=50 --save

# Launch the interactive line-oriented editor (path=value / save / quit)
sdk.py menu bare --edit
```

With a selected preset, `--save` writes only the edited fields to the preset's `images` section. This includes a preset selected by `product.yaml`. To start a new preset, create `configs/factory.yaml` with `format: 1` and `defaults: {}` on separate lines, then use `sdk.py menu --preset factory --edit`. With no preset, edits go to `product.yaml`. The editor validates the full plan, checks for concurrent changes to the product and selected preset, and replaces the edited file atomically.

---

## Bazel Rules Reference

### Product Resolution (`//bazel:plan.bzl`)

Each standalone project registers its own product in `MODULE.bazel`. The plan repository name must match the `load` in the project's `BUILD.bazel`.

```starlark
configure = use_repo_rule("@sifli_sdk//bazel:plan.bzl", "configure_product")
configure(
    name = "my_plan",
    product = "//:product.yaml",
)
```

Optional `contracts = {"<name>": "//path/to:component.yaml"}` supplies additional component manifests from external packages. Only the build reads this attribute. `sdk.py plan`, `menu`, `ptab`, `set-target`, `run`, `flash` and `test` resolve the product without it and report an unknown component. To use these commands, omit `contracts`, keep a copy of the manifest at `components/<name>/component.yaml` in the project and link the external library in `deps`.

A fixed `mode = "sram"` or `mode = "xip"` in `configure_product` selects the mode for that plan repository. Leave it unset in an ordinary application so the CLI can choose the mode. Bazel resolves the selection before loading the product's `BUILD.bazel`. The repository rule tracks the selection and the selected YAML file. The resulting plan supplies the exact part, platform, runtime and feature flags for each image’s configuration transition. The following commands reproduce CLI selections in standalone projects.

```sh
# sdk.py build --preset release in a default FreeRTOS project
bazel build -c opt //:firmware --repo_env=SIFLI_PRESET=release --platform_suffix=preset-release

# sdk.py build --target nano in a project based on minimal
bazel build -c opt //:firmware --repo_env=SIFLI_TARGET=nano --platform_suffix=target-nano

# sdk.py build --mode sram in a standalone SF32LB57-LCD application
bazel build -c opt //:firmware --repo_env=SIFLI_MODE=sram --platform_suffix=mode-sram

# sdk.py build --build-type debug
bazel build -c dbg //:firmware
```

`--build-type release` selects Bazel's `opt` compilation mode and `debug` selects `dbg`. Without `-c`, Bazel uses `fastbuild`, which applies the same compiler flags as `opt`. The [`.bazelrc`](../.bazelrc) sets `--strip=never` to keep debug information in that mode. Each mode has its own output tree.

In the SDK workspace, `sdk.py` scopes these variables to each product package, for example `SIFLI_PRESET_EXAMPLES_FREERTOS`, `SIFLI_TARGET_EXAMPLES_MINIMAL` and `SIFLI_MODE_EXAMPLES_SF32LB57_LCD_LVGL`. A multi-project build groups products by workspace and hardware selection.

A saved or one-off target, an explicit preset and an explicit mode each contribute to **Bazel's** output directory suffix, in that order. For example, `--target nano --preset freertos` on `nano_sht30` uses `--platform_suffix=target-nano-preset-freertos`. The [`.sdk/bazel-bin` link](#workspace-cache-and-cleanup) points to the latest build configuration. Use `bazel info -c opt bazel-bin --platform_suffix=target-nano` to locate the Nano outputs after switching targets. The [firmware output directory](#firmware-output-directory) chosen by `sdk.py` stays independent of this suffix.

To test both boot modes together, [`//tests:products_test`](../tests/products_test.py) includes the [SF32LB57-LCD LVGL application](../examples/sf32lb57_lcd_lvgl/BUILD.bazel) with its default mode and an [SRAM target](../tests/sram/sf32lb57_lcd_lvgl/BUILD.bazel) that uses `sf32lb57_lcd_lvgl_sram_plan`. Both targets share the application library and `product.yaml`.

To test several runtimes in one Bazel invocation, give each additional `configure_product` repository a distinct name and a fixed `preset` attribute. For example, `nano_sht30_freertos_plan` resolves `configs/freertos.yaml` independently of the command-line selection. The primary `nano_sht30_plan` leaves `preset` unset so it follows the CLI. See the [plan registrations](../MODULE.bazel) and the [FreeRTOS test target](../tests/nano_sht30/freertos/BUILD.bazel).

The rule paths below are relative to the SDK repository. Use the `@sifli_sdk` prefix for SDK labels in application code, for example `@sifli_sdk//bazel:product.bzl`. Use local labels such as `:defs.bzl` for files in the project's root package.

### Third-party sources

A standalone application can choose one source per dependency in its root `MODULE.bazel`. Each selection applies to every image in the project. Omit a selection to use the SDK default. Keep runtime and configuration choices on the [individual image](#image--product-rules). For example, selecting FreeRTOS sources leaves the runtime of a bare-metal image unchanged.

For example, create a project with `sdk.py init ../my_project --example freertos`. Place a FreeRTOS kernel checkout in a sibling directory named `FreeRTOS-Kernel`. To build that checkout with the SDK's CMSIS release, replace the contents of [`deps.MODULE.bazel`](../examples/freertos/deps.MODULE.bazel) in the project with the following declarations, then run `sdk.py build` from the project directory.

```starlark
freertos = use_extension("@sifli_sdk//components/freertos:extensions.bzl", "freertos")
freertos.local(path = "../FreeRTOS-Kernel")

cmsis = use_extension("@sifli_sdk//components/cmsis:extensions.bzl", "cmsis")
cmsis.release(version = "6.4.0")
```

When an example supplies `deps.MODULE.bazel`, `sdk.py init` adds `include("//:deps.MODULE.bazel")` to the generated module. Otherwise, put the declarations directly in `MODULE.bazel`. Keep each `use_extension` call and its selection together because [Bazel scopes variables to each file](https://bazel.build/versions/8.6.0/rules/lib/globals/module#include). Builds inside the SDK checkout use the [SDK's root module](../MODULE.bazel).

#### Available dependencies

Use `@sifli_sdk//components/<name>:extensions.bzl` with the symbol in the first column for `<name>`. For TLSF use `@sifli_sdk//components/memory:extensions.bzl`. For Picolibc use `@sifli_sdk//toolchains:picolibc.bzl`. The linked extensions list the component releases, archive checksums and patch sets. The `tools.picolibc` entry in [`tools/tools.json`](../tools/tools.json) supplies the version and digest for the installed Picolibc release.

| Symbol | SDK default | Upstream BUILD file and public targets | Standalone example |
| --- | --- | --- | --- |
| [`cmsis`](../components/cmsis/extensions.bzl) | CMSIS 6.4.0 | [`@cmsis_core`](../components/cmsis/cmsis.BUILD.bazel) provides `core`, `rtos2`, `systick` and `semihost` | [RTX5](../examples/rtx/deps.MODULE.bazel) |
| [`freertos`](../components/freertos/extensions.bzl) | FreeRTOS Kernel 11.2.0 | [`@freertos_kernel`](../components/freertos/kernel.BUILD.bazel) provides `headers` and `sources` including the Cortex-M33 port | [FreeRTOS](../examples/freertos/deps.MODULE.bazel) |
| [`rtx5`](../components/rtx5/extensions.bzl) | CMSIS-RTX 5.9.1 | [`@cmsis_rtx`](../components/rtx5/kernel.BUILD.bazel) provides `config`, `headers` and `sources` including the exception handlers | [RTX5](../examples/rtx/deps.MODULE.bazel) |
| [`tlsf`](../components/memory/extensions.bzl) | TLSF `046e3031054492dde4d9ff4b2e2e4a2bc61afdc4` | [`@tlsf`](../components/memory/tlsf.BUILD.bazel) provides the `tlsf` C library for the SDK heap | [SF32LB57-LCD memory](../examples/sf32lb57_lcd_memory/deps.MODULE.bazel) |
| [`littlefs`](../components/littlefs/extensions.bzl) | littlefs 2.11.2 | [`@littlefs`](../components/littlefs/upstream.BUILD.bazel) provides the `littlefs` C library without a heap or console output | [SF32LB57-LCD storage](../examples/sf32lb57_lcd_storage/deps.MODULE.bazel) |
| [`coremark`](../components/coremark/extensions.bzl) | EEMBC CoreMark 1.02 | [`@eembc_coremark`](../components/coremark/eembc.BUILD.bazel) provides `headers` and `sources` including the formatter | [SF32LB57-LCD CoreMark](../examples/sf32lb57_lcd_coremark/deps.MODULE.bazel) |
| [`bluetooth`](../components/bluetooth/extensions.bzl) | SiFli-Bluetooth `a057d208d7395567ed1bd8cbca8d29cc9b5df255` | [`@sifli_bluetooth`](../components/bluetooth/sifli.BUILD.bazel) provides `hci_types`, `host_headers`, `host_sources`, `host_secure_sources` and the targets behind the [SDK aliases](../components/bluetooth/BUILD.bazel) | [SF32LB57-LCD GATT](../examples/sf32lb57_lcd_gatt/deps.MODULE.bazel) |
| [`lvgl`](../components/lvgl/extensions.bzl) | LVGL 9.4.0 | [`@lvgl_src`](../components/lvgl/upstream.BUILD.bazel) provides `headers` and `sources` for each [image's `lv_conf.h`](display.md#configure-lvgl) | [SF32LB57-LCD DPI](../examples/sf32lb57_lcd_lvgl_dpi/deps.MODULE.bazel) |
| [`cherryusb`](../components/cherryusb/extensions.bzl) | CherryUSB 1.7.0 | [`@cherryusb_src`](../components/cherryusb/upstream.BUILD.bazel) provides `headers`, `device_sources`, `cdc_acm_sources`, `hid_sources`, `msc_sources` and `musb_dc_sources` for each image's `usb_config.h` | — |
| [`picolibc`](../toolchains/picolibc.bzl) | Picolibc 1.8.12 Arm sysroot | [`@picolibc`](../toolchains/picolibc.BUILD.bazel) provides the `headers`, `aapcs_vfp` and `aapcs_soft` directories | [SF32LB57-LCD libc](../examples/sf32lb57_lcd_libc/deps.MODULE.bazel) |

#### Select a release, archive or checkout

- `release(version = "...")` selects an SDK release. Use the full commit ID for TLSF and SiFli-Bluetooth. The SDK applies its release patches first, followed by the application's `patches` in order.
- `archive(url = "...", sha256 = "...")` takes a 64-digit hexadecimal SHA-256 digest. Use `strip_prefix` to remove the top-level directory and `type` when the URL lacks an archive suffix.
- `local(path = "...")` accepts an absolute path or one relative to the root project. Unpatched builds use the checkout directly. For a patched checkout, the SDK uses `uv` and Python 3.14 to stage a private copy under Bazel's output directory. Rebuilding picks up source and patch edits without modifying the checkout.

Archives and local checkouts receive only explicitly listed patches. For example, use the SDK's log integration with a compatible CoreMark archive.

```starlark
coremark = use_extension("@sifli_sdk//components/coremark:extensions.bzl", "coremark")
coremark.archive(
    url = "https://codeload.github.com/eembc/coremark/tar.gz/refs/tags/v1.02",
    sha256 = "83145c1d5dcfe5416f8662a9d33a64214b279afa8eb3dd81db16b689368b4e86",
    type = "tar.gz",
    strip_prefix = "coremark-1.02",
    patches = ["@sifli_sdk//components/coremark:log.patch"],
)
```

All three modes accept optional `build_file` and `patches` labels. For an application-owned BUILD file, set `build_file = "//third_party:custom.BUILD.bazel"` and export the file from `third_party/BUILD.bazel`. Preserve the public targets and providers consumed by the SDK. Supply unified diffs with `a/` and `b/` paths for Bazel's `-p1`. Check that a fork includes the port changes or supply compatible patches for [RTX thread-local storage and TLSF alignment](runtime-and-memory.md), [CoreMark reporting](flash-and-boot.md#coremark-benchmarking-componentscoremark) and the [Bluetooth host](bluetooth.md).

The [SF32LB57-LCD libc example](../examples/sf32lb57_lcd_libc/deps.MODULE.bazel) uses the installed Picolibc sysroot by default. An explicit `picolibc.release(version = "1.8.12")` selects the same files. A release with patches gets a private copy in the workspace so other projects keep using the original installation. Use `picolibc.archive(...)` or `picolibc.local(...)` for another [compatible sysroot](runtime-and-memory.md#picolibc--thread-local-storage-tls). The selection applies to both compilers.

#### Add an SDK port

In the example above, `freertos` holds a [Bazel module extension proxy](https://bazel.build/versions/8.6.0/rules/lib/globals/module#use_extension). The `.local(...)` call declares a tag. Bazel [collects tags](https://bazel.build/versions/8.6.0/external/extension#extension-usage) and evaluates the extension when the build needs the repository.

Define the component's extension with [`source_extension` and `pinned_archive`](../bazel/sources.bzl). The [LVGL port](../components/lvgl/extensions.bzl) shows how to specify the generated repository name, default version, BUILD file and pinned releases. In the [SDK module](../MODULE.bazel), call `use_extension` and import the generated repository with `use_repo`. The component's `BUILD.bazel` consumes the upstream targets. Application code keeps its SDK dependency labels and can omit `use_repo`. Cover source selection and patch isolation in [standalone tests](testing.md#third-party-source-tests).

### Image & Product Rules

Use [`firmware_application`](../bazel/application.bzl) for a single application. Give it the resolved plan and an image describing the application's dependencies. For example, a standalone project with a `my_plan` repository and an `:application` library uses the following declarations in `BUILD.bazel`.

```starlark
load("@my_plan//:plan.bzl", "PLAN")
load("@sifli_sdk//bazel:application.bzl", "firmware_application", "firmware_image")

exports_files(["product.yaml"])

firmware_application(
    plan = PLAN,
    app = firmware_image(deps = [":application"]),
)
```

The macro selects the packaging rules from `PLAN["mode"]`. Both modes expose `:firmware`. XIP also exposes `:ptab` and `:ftab`. The [dual-core SRAM example](../examples/dual/BUILD.bazel) supplies separate image definitions to the lower-level `firmware_product` rule.

| Rule / Macro | Load Path | Purpose |
| --- | --- | --- |
| `firmware_application(plan, app, name = "firmware")` | `//bazel:application.bzl` | Packages the application for the resolved boot mode |
| `firmware_image(deps, bindings, entry, platform_bindings, configs)` | `//bazel:product.bzl` | Describes one image's application libraries, component C binding generators, optional bare-metal entry, platform bindings and configuration targets |
| `component_deps(image)` | `//bazel:product.bzl` | Returns library targets for active components in `image` (excluding entry and layout components) |
| `firmware_images(name, plan, images)` | `//bazel:product.bzl` | Generates per-image platforms, linker scripts, `<prefix>.c`, transitioned ELFs, and raw `.bin` outputs |
| `firmware_product(name, plan, images)` | `//bazel:product.bzl` | Builds all images and packs a fixed-slot `firmware.bin` bundle + `firmware.manifest.json` |
| `blink_image(app = None, main = None, deps = [])` / `blink_product(name, plan, deps, main = None)` | `//components/blink:defs.bzl` | Attach `pulse_bindings` to the blink application. Pass `main = "main.c"` to build a local source or use `blink_image(app = ":application")` with an existing library. |
| `benchmark_image(plan, deps, main = "main.c")` | `//components/coremark:defs.bzl` | Bind a CoreMark application source to the SRAM or NOR XIP image's components. |
| `partition_table(name, plan, defines = {})` | `//components/ptab:defs.bzl` | Emits effective YAML and a C header for each partitioned image. |
| `sifli_ftab(name, plan, bootloader, app, extra_images = {}, **kwargs)` | `//components/ftab:defs.bzl` | Validates both binaries against `plan["ptab"]` and emits the ROM flash table. |
| `bootloader_image(plan, layout)` | `//components/bootloader:defs.bzl` | Describes the SDK BL2 image with the partition header and optional NOR clock setup. |
| `flash_product(name, plan, images, ptab, ftab)` | `//components/nor:defs.bzl` | Builds per-image ELFs and binaries, then creates the sparse NOR programming set and `flash.json`. |
| `nor_product(plan, app, bootloader = None, name = "firmware")` | `//components/nor:defs.bzl` | Declares the `:ptab`, `:ftab` and `:firmware` targets for a factory application and either the SDK BL2 or a supplied bootloader image. |

`firmware_image` provides the standard console, fault, memory, MPU and PSRAM bindings and emits the DMA access table when the image has grants or selects DMA or memory. For PSRAM, link one [preparation hook](runtime-and-memory.md#external-psram-componentspsram), such as `@sifli_sdk//components/boards/sf32lb57-lcd:psram`, in the application’s `deps`. Pass additional component generators via `bindings`. Include a runner in the application's `deps` when the host needs a test protocol, for example `@sifli_sdk//components/boards/sf32lb57-lcd:runner` for serial tests. Use `:blink_runner` for the RGB pulse application. An application can use [typed BSP libraries](hardware-and-silicon.md#sf32lb57-lcd-bsp-libraries-and-ownership) directly without a runner.

Use `firmware_image(configs = ...)` in `BUILD.bazel` to choose native configuration headers for one image. Each value names a header library relative to the calling package. The [image transition](../bazel/product.bzl) applies the choice to the library and all its consumers in that image. Omit a key to keep the default. Other images can supply different headers while sharing the same [upstream source](#third-party-sources).

| Key | Header exported by the application target | Configuration guide |
| --- | --- | --- |
| `freertos` | `FreeRTOSConfig.h` | [Kernel configuration](runtime-and-memory.md#kernel-configuration-per-image) |
| `rtx5` | `RTX_Config.h` | [Kernel configuration](runtime-and-memory.md#kernel-configuration-per-image) |
| `lvgl` | `lv_conf.h` | [LVGL configuration](display.md#configure-lvgl) |
| Label of a component's `:config` target | The header named in that component's `native_config` call | [Headers for other components](#headers-for-other-components) |

For example, `configs = {"freertos": ":kernel_config", "lvgl": ":lv_conf"}` selects two header libraries for an image. The runtime still comes from `images.<id>.runtime` in the product or preset. Bazel rejects unknown names, labels that do not exist, labels of targets other than a `:config`, aliases of a `:config` and two keys for the same component.

See [Flash, Boot & Benchmarking](flash-and-boot.md) for the inputs, generated headers and independent build targets.

#### Headers for other components

Any component can offer a per-image header, including a project-local component or one from another Bazel module. Call [`native_config(header, deps = [])`](../bazel/native_config.bzl) in its `BUILD.bazel` and depend on `:config` from every target that includes the header.

```starlark
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@sifli_sdk//bazel:native_config.bzl", "native_config")

native_config(header = "defaults/gate_conf.h")

cc_library(
    name = "gate",
    srcs = ["gate.c"],
    hdrs = ["gate.h"],
    visibility = ["//visibility:public"],
    deps = [":config"],
)
```

Keep the default header out of any directory whose sources or public headers include it by its bare name. A quoted `#include` searches the including file's directory first, so a `gate_conf.h` beside `gate.c` would come before the header that the image selects.

An application selects its own header by the label of that `:config` target. Labels resolve relative to the calling package.

```starlark
cc_library(
    name = "gate_conf",
    hdrs = ["config/gate_conf.h"],
    strip_include_prefix = "config",
    visibility = ["//visibility:public"],
)

firmware_application(
    app = firmware_image(
        configs = {
            "freertos": ":kernel_config",
            "//components/gate:config": ":gate_conf",
            "@vendor_lib//components/lib:config": ":lib_conf",
        },
        deps = [":application"],
    ),
    plan = PLAN,
)
```

The macro also publishes `:defaults`, which an application header can include by its full path to change only a few values. A header library selected by label cannot depend on the `:config` of another component that uses this label form, because Bazel reports a dependency cycle. Depend on that component's `:defaults` instead.

The FreeRTOS, RTX5 and LVGL ports pass `setting = True` and have an entry in `_IMAGE_CONFIGS` in [`product.bzl`](../bazel/product.bzl). This gives each port a dedicated build setting, so an LVGL configuration can include kernel headers. See the [FreeRTOS implementation](../components/freertos/BUILD.bazel) for a header that depends on the SDK clock.

### Build Settings & Platform Constraints

- [`//components/runtime:backend`](../components/runtime/BUILD.bazel) selects `freertos` (default), `baremetal` or `rtx5` for each image. Use `//components/runtime:freertos`, `//components/runtime:baremetal` or `//components/runtime:rtx5` in `select()` expressions.
- [`//bazel:part`](../bazel/BUILD.bazel) carries the lowercase part number from the plan for both `part` and `board` products. The [image transition](../bazel/product.bzl) sets it automatically. [Pinmux](pinmux.md) uses it to select the package. For example, `part: sf32lb57gyd7n6` and `board: sf32lb57-lcd` select the same package. Only the board selection adds a board constraint. Virtual images use an empty part string.
- [`//bazel:features`](../bazel/BUILD.bazel) lists active `<component>.<feature>` flags for each image, such as `pulse.trace`, `coremark.fast` and `coremark.size`.
- [`//components/freertos:config`](../components/freertos/BUILD.bazel), [`//components/rtx5:config`](../components/rtx5/BUILD.bazel) and [`//components/lvgl:config`](../components/lvgl/BUILD.bazel) use Bazel `label_setting` targets to forward the image's selected header libraries.
- [`//bazel:configs`](../bazel/BUILD.bazel) holds the header libraries that an image selects for all other components, keyed by the label of their `:config` target.
- `//toolchains:compiler` selects `gcc` (default) or `atfe` (shorthand `--config=atfe`). [Install ATfE](getting-started.md#selecting-a-firmware-compiler) with `./install.sh --with-atfe` before selecting it.
- [`//toolchains:debug`](../toolchains/BUILD.bazel) matches the `dbg` compilation mode used by [debug builds](#select-the-build-type). Use it in `select()` expressions for sources or `copts` specific to a debug build.

[`image_platform()`](../bazel/constraints.bzl) uses the resolved plan to compose one target platform per image. The component packages own each constraint. The platform inherits `@platforms//os:none`, `@platforms//cpu:armv8-m` and the processor from [`//components/arch/arm:cortex_m33_base`](../components/arch/arm/BUILD.bazel).

| Constraint setting | Values |
| --- | --- |
| `//components/arch:processor` | `//components/arch/arm:cortex_m33` |
| `//components/arch:abi` | `//components/arch/arm:aapcs_vfp`, `//components/arch/arm:aapcs_soft`, `//components/arch/arm:aapcs_vfp_short` (prebuilt archives only) |
| `//components/soc:soc` | `//components/soc/sf32lb52x`, `//components/soc/sf32lb57x`, `//components/soc/mps2_an505`. `//components/soc/sf32lb56x` and `//components/soc/sf32lb58x` provide pinmux constraints only. |
| `//components/soc:core` | `//components/soc:hcpu`, `//components/soc:lcpu`, `//components/soc:main` |
| `//components/boards:board` | `//components/boards/sf32lb57-lcd`, `//components/boards/mosaico`, `//components/boards/nano`, `//components/boards/lab` for products selecting an SDK board. A [project board](#authoring-a-project-board) adds its own value from the project's `components/boards/<name>`. |
| `//components/memory:execution_memory` | `//components/memory:xip` for execute-in-place images |
| `//components/nor:boot_controller` | `//components/nor:mpi2` (default) or `//components/nor:mpi3`, from the storage of the partition table |

Use `target_compatible_with` to require individual constraint values. For example, the [Bluetooth patch](../components/ble_controller/BUILD.bazel) requires both `//components/soc/sf32lb57x` and `//components/soc:lcpu`. For `select()`, the SoC package also provides `//components/soc/sf32lb57x:lcpu` as a `config_setting` matching both values.

Inspect the three target platforms of the SF32LB57-LCD GATT product from the SDK root.

```sh
bazel query --output=build 'kind("platform rule", //examples/sf32lb57_lcd_gatt:*)'
```

---

## Authoring Custom Components

Use [`examples/gate`](../examples/gate/) to explore a project-local component alongside the SDK's `pulse` component. The [`gate` component](../examples/gate/components/gate/) declares its configuration schema, checks for a text output capability, and claims a logical board output.

```sh
sdk.py init ../my_instrument --example gate
sdk.py menu ../my_instrument --set app.gate.status.delay_ms=10 --save
sdk.py build ../my_instrument
```

To define another local component, choose a name distinct from the SDK components and follow the same layout in your project.

1. Define the configuration schema and any checks, derived values, features, or claims in `components/<name>/component.yaml`.
2. In `components/<name>/BUILD.bazel`, export `component.yaml` and define a `cc_library(name = "<name>", ...)` target visible to the application.
3. Declare instances in `product.yaml` under `images.<id>.components.<name>`. Use `component_deps(PLAN["images"]["<id>"])` in the application's dependencies to link the active components.
4. If the application needs typed C definitions, add a binding function to the project's [`bindings.bzl`](../examples/gate/bindings.bzl). Load it in [`BUILD.bazel`](../examples/gate/BUILD.bazel) and pass the function to `firmware_image(bindings = {"<name>": <name>_bindings})`.

---

## Authoring a Project Board

A project can describe its own hardware without changing the SDK. Create one package per board beside `product.yaml`, with the same layout as an [SDK board](../components/boards/sf32lb57-lcd/).

```text
components/boards/acme57/
  board.yaml     Part, capabilities, memory and logical bindings
  ptab.yaml      Partition table, required for XIP
  BUILD.bazel    Board constraint and optional BSP libraries
```

Use lowercase letters, digits, hyphens and underscores for the name and choose one that no SDK board uses. Bazel watches both locations, so adding a board with a conflicting name later also stops the build.

**`board.yaml`** selects the SoC profile and the exact part. This example describes a board with SF32LB575UC7N6.

```yaml
format: 1
soc: sf32lb57x
part: sf32lb575uc7n6
cores:
  hcpu:
    capabilities: [text_log, usart1, i2c1]
    dma_masters: {mpi2_nor: [gpdma1, lcdc, ezip]}
memory:
  mpi1_psram: {source: mpi1}
  mpi2_nor: {source: mpi2}
nor: {erase_size: 0x1000}
bindings:
  status: {kind: pin, id: LED.STATUS, cores: [hcpu], value: 1}
```

- `capabilities` lists what the board wires up. Component checks and [`depends_on` in test cases](testing.md) read it.
- `dma_masters` lets DMA, LCDC and the [EZIP decoder](ezip.md) read the application's code partition in NOR. Without it, drivers reject `const` buffers in XIP mode with `SF_ERR_INVALID_ARG`. See [DMA access validation](runtime-and-memory.md#dma-access-validation-componentsmemoryregionsh).
- `memory` names the devices on the MPI buses. `source` alone refers to a device inside the package. For XIP, include every PSRAM of the package, because the default partition table reserves a window for it.
- An external NOR adds `type` and `size`, for example `mpi3_nor: {source: mpi3, type: nor, size: 0x1000000}`. The partition table takes the device from here. Reserve its pads under `fixed`, as the [Mosaico profile](../components/boards/mosaico/board.yaml) does.
- `nor` enables XIP. An SF32LB57 part needs [bootable NOR](hardware-and-silicon.md#package-limits-for-sf32lb57-boards) on MPI2 or MPI3, and an SF32LB52 part needs it on MPI2. `erase_size` must be a multiple of 4096, the sector size of the [storage components](storage.md). For an SRAM-only board, omit `nor`, the NOR in `memory`, its `dma_masters` entry and `ptab.yaml`.
- `bindings` gives components names to claim. `value` is the logical channel that the board's output code receives. The wiring stays in C.

**`ptab.yaml`** places the application. The [chip defaults](flash-and-boot.md#addresses-and-lifetimes) add the flash table, the bootloader and the RAM windows. A project can still adjust the table with [overlays](flash-and-boot.md#project-overlays).

```yaml
version: 3
chip: SF32LB575UC7N6
partitions:
  - {name: main, type: app, subtype: factory, core: HCPU, region: mpi2, offset: 0x20000, size: 7MB}
```

**`BUILD.bazel`** defines a constraint value with the same name as the directory. Add a `cc_library` for each C helper that applications link.

```starlark
load("@rules_cc//cc:cc_library.bzl", "cc_library")

constraint_value(
    name = "acme57",
    constraint_setting = "@sifli_sdk//components/boards:board",
    visibility = ["//visibility:public"],
)

cc_library(
    name = "i2c",
    srcs = ["i2c.c"],
    hdrs = ["i2c.h"],
    implementation_deps = ["@sifli_sdk//components/pinmux"],
    target_compatible_with = [
        "@sifli_sdk//components/soc/sf32lb57x",
        "@sifli_sdk//components/soc:hcpu",
    ],
    visibility = ["//visibility:public"],
    deps = ["@sifli_sdk//components/i2c_master"],
)
```

The [SF32LB57-LCD I²C helper](../components/boards/sf32lb57-lcd/i2c.c) shows the C side. The application adds `//components/boards/acme57:i2c` to its `deps` and includes `components/boards/acme57/i2c.h`. BSP libraries of an SDK board describe that board's wiring, so link them only when your board matches it.

Select the board with `board: acme57` in `product.yaml` or locally with `set-target`.

```sh
sdk.py init ../my_product --example minimal
cd ../my_product
# Add components/boards/acme57/ here
sdk.py set-target acme57
sdk.py plan
sdk.py build
sdk.py flash --dry-run
```

Check the [package limits](hardware-and-silicon.md#package-limits-for-sf32lb57-boards) for NOR, PSRAM and Bluetooth before choosing a part.

---

## `sdk.py` CLI & Plugin Extension System

`sdk.py` uses Click with an atomic extension registry (`tools/sdk_py_actions/cli/`, API version `2`).

### Global Options

```sh
sdk.py [--version] [-C|--project-dir PATH] [-B|--build-dir PATH] \
       [-v|--verbose] [--no-hints] [--strict-extensions] <command> ...
```

Use `-C` to change the working directory and `-B` to select the [firmware output directory](#firmware-output-directory). `sdk.py` also supports recursive response files via `@args.rsp` (escape a literal `@` with `@@`).

### Built-In Commands

| Command | Extension | Description |
| --- | --- | --- |
| `sdk.py init PATH [--example NAME \| --part PART]` | `core_ext` | [Create a standalone Bzlmod project](getting-started.md#creating-a-standalone-project) from any discovered example or a minimal SRAM template for a part. Defaults to `freertos`. |
| `sdk.py set-target TARGET [PRODUCT]` | `core_ext` | Save an SDK board, project board or part for this project. Use `--reset` in place of `TARGET` to clear the selection. |
| `sdk.py plan [--mode MODE] [--json] [--target TARGET] [PRODUCT]` | `core_ext` | Validate and inspect a resolved product plan |
| `sdk.py ptab usage [--mode MODE] [PRODUCT\|--file PATH] [--json]` | `ptab_ext` | Inspect partition storage and execution windows |
| `sdk.py ptab export [--mode MODE] [PRODUCT\|--file PATH] [-o PATH]` | `ptab_ext` | Export a resolved v3 table |
| `sdk.py ezip IMAGE... [-o DIRECTORY] [--format FORMAT] [--binary]` | `ezip_ext` | [Compress PNG and GIF files](ezip.md#compress-outside-a-build) for the EZIP decoder |
| `sdk.py ptm check\|build SOURCE [-o PATH] [--dynamic]` | `ptm_ext` | [Check or compile a `.ptm` program](ptm-language.md#check-and-compile) |
| `sdk.py ptm asm SOURCE [-o PATH]` | `ptm_ext` | [Assemble a `.pasm` program](ptm-assembler.md) |
| `sdk.py ptm dis WORDS...` | `ptm_ext` | Disassemble PTM instruction words |
| `sdk.py menu [--mode MODE] [--set K=V] [--edit\|--save] [PRODUCT]` | `core_ext` | Inspect or edit component configuration |
| `sdk.py build [--mode MODE] [--build-type debug\|release] [-t gcc\|atfe] [--target TARGET] [PRODUCTS...]` | `core_ext` | Build firmware via Bazel and copy final files to each project's `build/` or the destination selected by `-B`. Updates the [compilation database](#editor-support). |
| `sdk.py cache info [PRODUCT] [--json]` | `core_ext` | Show [local Bazel state and global download cache](#workspace-cache-and-cleanup) paths and sizes |
| `sdk.py clean [PRODUCT]` | `core_ext` | Remove the selected project's published firmware from the default or `-B` directory |
| `sdk.py fullclean [PRODUCT]` | `core_ext` | Clear workspace Bazel state and links and clean the selected project, if any |
| `sdk.py silicon [--part PART] [--json] [MODEL]` | `core_ext` | Inspect and validate SiliconSchema chip databases |
| `sdk.py verify [-t gcc\|atfe]` | `core_ext` | Run unit tests, Bazel test suite, and QEMU tests |
| `sdk.py flash [--mode MODE] [--build-type debug\|release] [--port DEV\|--dry-run] [--app-only\|--backup\|--baseline PATH] [--monitor] [PRODUCT]` | `flash_ext` | [Program SF32LB57 NOR firmware](flash-and-boot.md#programming-nor-flash-sdkpy-flash) with `sftool` and verify each image |
| `sdk.py monitor --port DEV [--baud N] [--reset] [--timestamps] [PRODUCT]` | `flash_ext` | [Show the console of a board](logging.md#serial-monitor) and explain fault records |
| `sdk.py probe --port DEV` | `flash_ext` | Read chip `IDR`, `CPUID`, and `VTOR` over UART debug |
| `sdk.py run [--mode MODE] [--build-type debug\|release] [--port DEV] [--timeout N] [PRODUCT]` | `flash_ext` | Run in QEMU, load into SRAM, or verify installed NOR firmware |
| `sdk.py lab-agent -c CONFIG [--host] [--port] [--list] [--check]` | `lab_ext` | Check, list, or serve hardware testbeds |
| `sdk.py test <info\|list\|plan\|run\|fixtures\|binding\|params>` | `test_ext` | Discover, plan, and execute QEMU or HIL test suites |

### Writing CLI Extensions

`sdk.py` discovers extensions in three layers:
1. Built-in extensions in `tools/sdk_py_actions/*_ext.py`
2. External directories listed in `SIFLI_SDK_EXTRA_ACTIONS_PATH` (`*_ext.py` or `*_ext/__init__.py`)
3. Project-local `<project_dir>/sdk_ext.py`

The extension loader looks for the nearest `.project.toml` or `product.yaml` from the working directory or `-C`. A `.project.toml` can define an extension directory inside a project. Built-in product commands still locate the enclosing `product.yaml`.

External and project plugins register inside an atomic transaction (`registry.transaction()`) and are rolled back cleanly on error unless `--strict-extensions` is passed.

```python
EXTENSION_ID = "my_tools"
EXTENSION_VERSION = "0.1.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = "0.1.0"


def _status(sdk_ctx):
    sdk_ctx.logger.info("Project: %s (build: %s)", sdk_ctx.project_dir, sdk_ctx.build_dir)


def register(registry):
    registry.command("my/status", _status, help="Print project paths.")
```

Every command callback receives `sdk_ctx` (`SdkContext`) exposing `project_dir`, `build_dir`, `env`, `logger`, `runner` (`CommandRunner`), and `config` (`SdkConfig`). Extensions receive the absolute path of `<project_dir>/build` by default. With `-B`, `sdk_ctx.build_dir` holds the resolved path and `sdk_ctx.config.build_dir_explicit` is true. The built-in firmware commands apply the [destination rules](#firmware-output-directory) separately to each selected project.
