# Agent Guidelines

This document defines the engineering conventions, architectural boundaries, and mandatory workflow rules for AI coding agents working in **SiFli SDK Next**.

---

## Mandatory Workflow Rules

Follow these rules strictly on every task without exception:

### 1. Format Code with `clang-format` Before Every Commit

Before creating any `git commit` that adds or modifies C/C++ source or header files (`*.c`, `*.cc`, `*.h`), format all touched C/C++ files using **`clang-format` 23.1.2**, the version CI checks, with the repository's root [`.clang-format`](.clang-format) configuration:

```sh
clang-format -i <modified_c_and_h_files...>
```

Verify no formatting drift remains before staging:

```sh
clang-format --dry-run --Werror <modified_c_and_h_files...>
```

Do not override `.clang-format` style settings (`LLVM` base, 4-space indent, 100-column limit, Linux brace style, `SortIncludes: Never`, `AlignConsecutiveMacros: Consecutive`).

### 2. Commit Using Conventional Commits After Each Completed Feature

After completing each feature, fix, or cohesive unit of work—and after formatting and verification pass—create a `git commit` following the [Conventional Commits 1.0.0](https://www.conventionalcommits.org/) specification:

```text
<type>(<optional-scope>): <short imperative summary>

[optional body explaining why and key design decisions]

[optional footer(s), e.g., BREAKING CHANGE: ...]
```

Allowed commit types:

| Type | Use For |
| --- | --- |
| `feat` | A new SDK capability, component, driver API, board, or CLI feature |
| `fix` | A bug fix in firmware, build rules, configuration engine, or tooling |
| `docs` | Documentation additions or updates |
| `refactor` | Code restructuring without external behavior changes |
| `perf` | Performance or footprint optimizations |
| `test` | Adding or updating unit, emulation, QEMU, or HIL tests |
| `build` | Bazel rules, Bzlmod dependencies, toolchains, or packaging changes |
| `ci` | CI workflows or automation infrastructure |
| `style` | Formatting or style-only changes (no logic impact) |
| `chore` | Maintenance tasks not covered above |

Commit guidelines:
- Use lowercase `type` and concise `scope` (typically the component or subsystem name, e.g., `feat(spi_master): add circular DMA streaming`, `fix(memory): preserve alignment on realloc move`, `docs(bluetooth): document GATT server configuration`).
- Write the summary in the imperative mood, without a trailing period, under 72 characters.
- Keep commits atomic: one completed feature or fix per commit.

---

## Architecture Principles

### Everything is a Component

Every capability in the SDK lives in a self-contained directory under `components/<name>/`. Respect these boundaries:

1. **Declarative configuration first**: Component configuration belongs in `component.yaml` (Draft 2020-12 JSON Schema, CEL `derive`/`checks`/`features`/`claims`). Never introduce ad-hoc global preprocessor macro headers when typed Starlark bindings (`bindings.bzl`) or Bazel feature flags (`//bazel:features`) express the configuration cleanly.
2. **Static resource ownership**: Declare build-time resources in `components/soc/<soc>/platform.yaml` and optional `components/boards/<board>/board.yaml`. Check declared claims and memory regions through `component.yaml` `claims` and `tools/memory_plan.py`. Application and BSP C code own the wiring and lifetimes of devices they open directly. List the controllers that an image's C code opens in [`images.<id>.peripherals`](docs/build-and-configuration.md#controllers-opened-in-c). A driver with one descriptor per controller names it in the `symbol` of its `platform.yaml` alias, so that the packer can check which images link it.
3. **Strict layering**:
   - `components/silicon_schema` & `components/ll`: SoC metadata and `static inline` register accessors.
   - `components/cmsis`, `components/startup`, `components/clock`, `components/delay`: Core startup, IRQ tables, and clocking. HCLK changes at run time through [`components/clock`](docs/clock.md). Read rates with `sf_clock_get_hz()` and attach a client in any driver whose timing follows HCLK or a PCLK. Switch peripheral clocks only with [`gate.h`](docs/clock.md#peripheral-clock-gates): open enables and resets, close disables.
   - `components/runtime`, `components/baremetal`, `components/freertos`, `components/rtx5`: Uniform runtime API (`api.h`, `time.h`, `mutex.h`) behind `//components/runtime:backend`.
   - `components/driver` + peripheral drivers (`dma`, `i2c_master`, `spi_master`, `uart_driver`, `aw9523`, etc.): OS-independent, thread-safe, opaque-handle APIs returning `sf_err_t`, using `sf_driver_port_t` / `sf_mutex_t` and static storage (avoid hidden heap allocations in drivers).
   - `components/boards/<board>/` contains the board profile, platform constraint and BSP C code. A project can hold its own boards in the same layout beside `product.yaml`, under names distinct from the SDK boards. Keep the constraint independent of the explicitly linked Bazel targets for helpers, test runners and `output` / `log` sinks.
   - `components/memory`, `components/mpu`, `components/psram`: Coordinated memory layout, MPU/cache attributes, and TLSF allocation.
   - `components/hci`, `components/ble_controller`, `components/bluetooth`, `components/ble_host`: Dual-core Bluetooth LE subsystem.
4. **One Bazel transition per image**: `bazel/product.bzl` transitions every image onto its own `platform`, `//components/runtime:backend`, and `//bazel:features`. Keep `target_compatible_with` accurate on every target so incompatible targets fail cleanly at analysis time and host `cc_test` targets remain buildable on the host toolchain.
5. **Flashing is never a Bazel action**: Build rules emit verified binaries, `ftab.bin`, and `flash.json` manifests; hardware programming happens exclusively through `sdk.py flash` or `sdk.py lab-agent`.

### Third-Party Component Sources

For third-party libraries with application-selectable sources, reuse [`source_extension` and `pinned_archive`](bazel/sources.bzl). Follow the [LVGL port](components/lvgl/extensions.bzl) when adding a component.

1. Export the extension from `components/<name>/extensions.bzl`. Keep the default version, pinned releases, SHA-256 digests, patches and `upstream.BUILD.bazel` with the component.
2. In the [SDK module](MODULE.bazel), call `use_extension` and import the generated repository with `use_repo`. Consume its targets in the component's `BUILD.bazel`. Applications depend on the stable SDK component target.
3. Let the root module select at most one source per component across all images. Omit the selection for the SDK default. The proxy returned by `use_extension` accepts `release(version = ...)`, `archive(url = ..., sha256 = ...)` or `local(path = ...)`. Keep the proxy and selection together in `MODULE.bazel` or an example's [`deps.MODULE.bazel`](examples/sf32lb57_lcd_lvgl_dpi/deps.MODULE.bazel).
4. Support optional `build_file` and ordered `patches` in all three modes. Replacement BUILD files must expose the targets the component consumes. Apply SDK patches first for releases. Archives and local sources receive only explicitly requested patches. Always patch an isolated copy of a local checkout.
5. Keep native configuration headers per image. Use [`native_config`](bazel/native_config.bzl) to expose the component's `:defaults` and `:config` targets. An image selects its header with the label of `:config`, as in `firmware_image(configs = {"//components/<name>:config": ":my_conf"})`, and the library and its consumers see the same header. This form needs no registration. Only an SDK port whose headers other configurations include passes `setting = True` and registers a short key in the [image transition](bazel/product.bzl). See [FreeRTOS and RTX5](docs/runtime-and-memory.md) for examples.

Cover source overrides and patch isolation in standalone builds. See the [mixed dependency test](tests/sources_standalone.py), [LVGL image configuration test](tests/lvgl_standalone.py) and [third-party source guide](docs/build-and-configuration.md#third-party-sources).

---

## Repository Map

| Path | Responsibility |
| --- | --- |
| `MODULE.bazel`, `.bazelrc`, [`.bazelversion`](.bazelversion) | Bzlmod dependencies, product plan repo rules and the Bazel version pin |
| `bazel/` | Product resolution, image rules, platform composition and the `//bazel:features` setting |
| `components/ptab/`, `components/ftab/` | PTAB resolves the partition layout and SoC defaults. FTAB defines the ROM table format in `format.py` for both the Python generator and the C reader. |
| `components/nor/`, `components/bootloader/` | NOR assembles the programming set and manifest. The second-stage bootloader (BL2) checks the application and transfers control. |
| `components/runtime/` | Per-image `//components/runtime:backend` selection and mutex backend |
| `components/arch/`, `components/soc/` | Processor, ABI, base platform, SoC and core constraints. `components/memory/` owns XIP. |
| [`components/boards/`](components/boards/) | One package per board with `board.yaml`, optional `ptab.yaml`, the board constraint and separate BSP library targets |
| `toolchains/` | Bazel repository rules for the installed GCC, ATfE and Picolibc packages, plus shared Cortex-M33 flags |
| `components/` | All SDK components (silicon, startup, runtimes, drivers, BSPs, memory, Bluetooth, benchmarks) |
| `examples/` | Buildable products for `lab`, `nano`, `sf32lb57-lcd`, `sf32lb52-lcd`, `mosaico` and exact SF32 parts. Each product is a starting point for `sdk.py init --example`, including `gate` with a local component. |
| `examples/<name>/configs/` | Optional project-local presets copied by `sdk.py init` |
| `tools/` | Configuration resolver, memory planner, ELF packer, flash/RAM runners, `sdk_py_actions`, `sdk_test`, `lab_agent` |
| [`tools/tools.json`](tools/tools.json) | Installer profiles and tool definitions shared by the installer and Bazel. Keep profile membership in `profiles`, platform downloads and SHA-256 digests in `tools`, and the Bazel version only in `.bazelversion`. |
| `tests/` | Host C unit tests, Python `unittest` suites, LL header compile checks, and Unicorn emulation tests |
| `docs/` | English technical documentation suite |
| `sdk.py` | Developer CLI entry point (Click + plugin extension registry) |

---

## Build, Test, and Verification Commands

Run `./install.sh` from the SDK root to prepare the [shared toolchains](docs/getting-started.md#what-the-installer-manages). On macOS and Linux, use `./install.sh --with-atfe` to include Clang. Activate the environment in each shell.

```sh
source ./export.sh
```

Common commands during development:

```sh
# From a project or its subdirectories, omit the product argument
sdk.py plan --json
sdk.py build

# From the SDK root, name products or use -C
sdk.py build freertos minimal
sdk.py build -t atfe sf32lb57_lcd_gatt         # Optional ATfE Clang on macOS and Linux
sdk.py -C examples/minimal plan --target SF32LB52JUD6
sdk.py build minimal --target nano      # One build only
sdk.py build minimal --build-type debug # -Og instead of the default -Os
sdk.py -C examples/minimal -B build/sf32lb57-lcd build --target sf32lb57-lcd
sdk.py build sf32lb57_lcd_lvgl                 # Default NOR XIP on SF32LB57-LCD
sdk.py -C examples/sf32lb57_lcd_lvgl -B build/sram build --mode sram
sdk.py flash sf32lb57_lcd_lvgl --dry-run    # Verify XIP files offline
sdk.py flash hello --port DEVICE --monitor  # Program a board and show its console
sdk.py cache info sf32lb57_lcd_lvgl --json  # Inspect local state and global downloads

# Run all offline tests (Python unittest + Bazel tests + QEMU smoke tests)
sdk.py verify

# Run targeted tests
python3 -m unittest discover -s tests
bazel test //tests:all --test_output=errors
bazel test //components/<name>:<name>_test
sdk.py test list
sdk.py test run -p lab --backend qemu --tag qemu

# Exercise shared toolchains and standalone source selection separately from sdk.py verify
python3 -m unittest discover -s tests -p toolchains_standalone.py
python3 -m unittest discover -s tests -p sources_standalone.py
python3 -m unittest discover -s tests -p lvgl_standalone.py

# Format C/C++ files before committing
clang-format -i <files...>

# Lint/format check Python code (line length 100 per pyproject.toml)
ruff check tools tests sdk.py
```

Use `sdk.py set-target TARGET` in a project to save a local board or part in `.sdk-target` and `sdk.py set-target --reset` to restore the manifest default. Prefer `--target` for one-off `plan` and `build` checks to preserve the developer's [project selection](docs/build-and-configuration.md#project-and-target-selection).

Keep applications independent of [boot mode](docs/build-and-configuration.md#select-the-boot-mode). Ordinary SF32LB57-LCD, SF32LB52-LCD and Mosaico applications default to NOR XIP. Use `--mode sram` per invocation to build or run a volatile image. Check both modes when changing shared application or packaging logic. The standalone `dual` bundle requires SRAM, and the Bluetooth ROM extension requires XIP.

Find final firmware in `build/` beside each project's `product.yaml`. Put [`-B PATH`](docs/build-and-configuration.md#firmware-output-directory) before the command to keep a separate set of outputs. Relative paths start in the working directory or the directory selected with `-C`. Direct Bazel builds and automated tests use Bazel's output tree.

Run native Bazel commands from the workspace root containing `MODULE.bazel`. Bazel keeps its [workspace state](docs/build-and-configuration.md#workspace-cache-and-cleanup) in `.sdk/bazel/` and its output links under `.sdk/`. Exclude this generated tree from source searches. Use `sdk.py clean` for a project's published files and the same `-B` as the build for a custom destination. `sdk.py fullclean` also clears local Bazel state for **every project sharing the workspace**. From the SDK root with no product, `fullclean` clears only the workspace state. Both commands preserve shared toolchains and global downloads.

---

## Coding Conventions

### C / C++

- **Formatting**: Always run `clang-format` using `.clang-format`.
- **Standard library & toolchain compatibility**: Firmware compiles with `-nostdinc -ffreestanding -Wall -Wextra -g3` and `-Os` (`-Og` with `--build-type debug`) against Picolibc 1.8.12 under both GCC 14.2.1 and ATfE Clang 23.1.0. Keep code warning-free under both compilers and build types.
- **No implicit heap in drivers**: Peripheral drivers use caller-owned buffers and bounded static pools. Dynamic allocation belongs in `components/memory` or application code.
- **DMA safety**: Validate buffers with `sf_mem_dma_accessible()` / `sf_mem_master_accessible()` before arming DMA transfers; never allow cached regions to be marked DMA-accessible without respecting MPU policy.
- **ISR & lock discipline**: `sf_mutex_take()` is non-recursive and task-context-only (rejects ISR calls). DMA/peripheral callbacks execute in interrupt context at NVIC priority 5 and must never call blocking driver or logging APIs.
- **Host testability**: Separate OS/hardware-independent driver logic from silicon register adapters (`port.h` + `sf57.c`) so host `cc_test` targets exercise core state machines and concurrency under POSIX `pthread` mutexes.

### Python & Starlark

- **Python**: Target Python 3.14 (`pyproject.toml`, `uv.lock`). Follow `ruff` with `line-length = 100`. Use `tools/yaml_io.py` for strict YAML loading (unique keys, no aliases) and `referencing.Registry()` with Draft 2020-12 schemas to forbid network `$ref` lookups.
- **Starlark / Bazel**: Keep `BUILD.bazel` and `*.bzl` files deterministic and hermetic. Whenever adding a new example under `examples/`, register its `configure_product` repo rule in `MODULE.bazel` and cover it in `tests/` where appropriate.

### Documentation

- Write all documentation in **English**, except `README_CN.md` (which mirrors `README.md` in Simplified Chinese).
- Describe the **capabilities, contracts, and usage** that the SDK provides in timeless present tense. Never write migration logs, refactoring histories, or past-vs-present comparisons.
- Keep `docs/components.md` and relevant domain guides updated whenever adding or changing a component, board, CLI command, or public API.
