# Getting Started

This guide covers setting up the **SiFli SDK Next** host environment, choosing a firmware compiler, building and simulating firmware, and creating standalone projects.

## Host Prerequisites

- Put **[uv](https://docs.astral.sh/uv/getting-started/installation/)** on `PATH` to manage Python 3.14 and the locked Python dependencies.
- **Git** initializes and checks the SiliconSchema submodule in a Git checkout.
- For host unit tests (`cc_test`), install a **host C/C++ compiler** such as Xcode Command Line Tools on macOS, GCC or Clang on Linux, or MSVC on Windows.
- Install **`qemu-system-arm`** to run the `lab` virtual board (Arm MPS2-AN505) or `sdk.py verify`.

The [SDK tool manifest](../tools/tools.json) covers these host platforms.

- `darwin-arm64`, `darwin-x86_64`
- `linux-arm64`, `linux-x86_64`
- `windows-x86_64`

## Installation & Shell Activation

Run the installer from the SDK root directory, then activate the environment in each new shell session. SDK examples and standalone projects share the installed firmware tools. For Clang builds on macOS or Linux, include [`--with-atfe`](#selecting-a-firmware-compiler) during installation or run the installer again with that option later.

### macOS & Linux (Bash / Zsh)

```sh
./install.sh
source ./export.sh
```

### Windows (PowerShell)

```powershell
.\install.ps1
. .\export.ps1
```

### What the Installer Manages

The [installer](../tools/sdk_env.py) initializes `components/silicon_schema/upstream` at the SDK's pinned commit. It uses uv to find or obtain Python 3.14 and sync the virtual environment from `pyproject.toml` and `uv.lock`.

The installer and Bazel share [`tools/tools.json`](../tools/tools.json). Its `profiles` section lists which tools to install. The `tools` section describes each tool and its platform downloads. The installer reads the Bazel version from [`.bazelversion`](../.bazelversion) and all other managed tool versions from `tools`.

All paths in the table are relative to `SIFLI_SDK_TOOLS_PATH`, which defaults to `~/.sifli`. With Python 3.14 available, run `./install.sh --dry-run` to see the exact paths for your host.

| Installed files | Source | Directory |
| --- | --- | --- |
| Python environment | [uv.lock](../uv.lock) | `next/envs/<host>/<lock-hash>/` |
| Bazel and sftool | `releases.bazel.build` and [OpenSiFli/sftool](https://github.com/OpenSiFli/sftool/releases) | `next/tools/<host>/<tool>-<version>-<hash>/` |
| Arm GCC 14.2.1 | [OpenSiFli/crosstool-ng](https://github.com/OpenSiFli/crosstool-ng/releases/tag/14.2.0-20250221) | `next/toolchains/<host>/gcc-14.2.1-<hash>/` |
| Picolibc 1.8.12 | [Picolibc Arm sysroot](https://github.com/picolibc/picolibc/releases/tag/1.8.12) | `next/toolchains/any/picolibc-1.8.12-<hash>/` |
| Optional ATfE 23.1.0 | [Arm Toolchain for Embedded](https://github.com/arm/arm-toolchain/releases/tag/release-23.1.0-ATfE) | `next/toolchains/<host>/atfe-23.1.0-<hash>/` |

The installer verifies each download against the SHA-256 digest in `tools/tools.json`. The first 12 hexadecimal digits of the digest form the directory suffix. This lets multiple releases coexist. Workspaces using the same installation root and pins share the extracted files. Bazel links each workspace to the compiler and sysroot selected for that build. [Workspace cleanup](build-and-configuration.md#workspace-cache-and-cleanup) preserves those installations.

Bazel resolves CMSIS, runtime kernels, its own Python toolchain and other module dependencies on demand. The first build may require network access even after a successful offline installation.

### Installer Profiles, Mirrors, and Offline Mode

The `default` profile installs Bazel, `sftool`, Arm GCC and Picolibc. Choose `build` to omit `sftool` on machines that only build firmware. Use the same profile for installation, verification and activation. On macOS and Linux, `--with-atfe` adds Clang to either profile.

```sh
./install.sh --profile build
./install.sh --check --profile build
source ./export.sh --profile build
```

To verify an installation offline, run `./install.sh --check`. This checks the full contents of the installed toolchain directories against their recorded digests. Rerunning the installer checks the same files and repairs damaged installations. Include `--with-atfe` to check or repair the optional compiler.

The following examples use the default profile.

```sh
# Sync to this checkout's pins
./install.sh update

# Preview actions without modifying disk
./install.sh --dry-run

# Use China mirrors for uv Python, GitHub release assets, and PyPI
SIFLI_SDK_MIRROR_CHINA=1 ./install.sh

# Custom cache directory and offline installation
./install.sh --cache-dir /path/to/cache
./install.sh --offline --cache-dir /path/to/cache
```

The installer caches host tools and firmware archives in `~/.sifli/cache/dist/` by default. For a fresh offline installation, supply the archives under `<cache-dir>/dist/`, Python 3.14, the uv package cache and a populated SiliconSchema checkout. Use `uv cache dir` to locate the Python package cache. Git and Bazel use their own download settings.

To share a custom installation, export the same `SIFLI_SDK_TOOLS_PATH` before installing and activating each SDK checkout.

| Variable | Purpose |
| --- | --- |
| `SIFLI_SDK_TOOLS_PATH` | Root directory for managed environments and tools (default: `~/.sifli`) |
| `SIFLI_SDK_CACHE_PATH` | Download archive cache directory (default: `<tools_path>/cache`) |
| `SIFLI_SDK_MIRROR_CHINA` | Enables China mirrors for Python downloads, GitHub assets (`downloads.sifli.com`), and PyPI (USTC) |
| `SIFLI_SDK_GITHUB_ASSETS` / `SIFLI_SDK_MIRROR` | Custom mirror base URL for release assets |
| `SIFLI_SDK_PYPI_DEFAULT_INDEX` | Custom PyPI index URL for locked dependency installation |
| `SIFLI_SDK_OFFLINE` | Restricts the installer to cached artifacts and sets `UV_OFFLINE=1` during installation |
| `SIFLI_SDK_TOOLCHAIN` | Default compiler for `sdk.py` commands, set by activation (`gcc` or `atfe`) |

### Exported Shell Variables

Sourcing `export.sh` or `export.ps1` checks the selected toolchain's installation record, directory layout and executable permissions offline. Activation prepends the managed Python environment, host tools and SDK root to `PATH`. The cross-compiler directories stay off `PATH`. Bazel selects the firmware compiler independently of the host compiler.

Activation exports the absolute `SIFLI_SDK_TOOLS_PATH` so Bazel can locate the shared installation from any workspace. It also sets `SIFLI_SDK_PATH`, `SIFLI_SDK`, `SIFLI_SDK_VERSION`, `SIFLI_SDK_PROFILE`, `SIFLI_SDK_TOOLCHAIN`, `SIFLI_SDK_PYTHON_ENV_PATH`, `SIFLI_SDK_PYTHON`, and `VIRTUAL_ENV`. On PowerShell, `export.ps1` also defines the `sdk.py` command wrapper.

## Selecting a Firmware Compiler

SiFli SDK Next supports two Cortex-M33 cross-compilers that share a [Picolibc sysroot](runtime-and-memory.md#picolibc--thread-local-storage-tls) with Arm multilib libraries (`aapcs_vfp` and `aapcs_soft`). The SDK defaults to Picolibc **1.8.12**.

| Toolchain | Flag | Compiler | Host Support |
| --- | --- | --- | --- |
| **OpenSiFli Arm GCC** (default) | `-t gcc` | Arm GCC `14.2.1` (`crosstool-ng 14.2.0-20250221`) | Linux and macOS (x86-64 and Arm64), Windows (x86-64) |
| **Arm Toolchain for Embedded (ATfE)** | `-t atfe` or `--config=atfe` | Clang `23.1.0` + `lld` + `compiler-rt` | Linux and macOS (x86-64 and Arm64) |

Install ATfE alongside GCC on macOS or Linux. The installer keeps GCC as the default. Use `-t` to choose the compiler for one `sdk.py` command or the shell session.

```sh
./install.sh --with-atfe
./install.sh --check --with-atfe
source ./export.sh

# Per-command selection
sdk.py build sf32lb57_lcd_gatt -t atfe
bazel build --config=atfe //examples/sf32lb57_lcd_gatt:firmware

# Session default via export.sh
source ./export.sh -t atfe
sdk.py build sf32lb57_lcd_gatt
sdk.py build sf32lb57_lcd_gatt -t gcc
```

Use `./install.sh --profile build --with-atfe` for a build-only installation. Pass `--profile build` when checking and activating it. If Bazel reports a missing toolchain, run the matching installer command in the SDK checkout and activate that environment again.

## First Build and Simulation

After activating the environment, enter an example and run `sdk.py build`. The CLI finds `product.yaml` in the current directory or an ancestor. Standalone projects use the same commands.

```sh
cd examples/minimal
sdk.py plan
sdk.py build
sdk.py set-target nano
sdk.py build                                              # Nano ELF at build/firmware_app.elf
sdk.py -B build/sf32lb57-lcd build --target sf32lb57-lcd  # SF32LB57-LCD XIP set in build/sf32lb57-lcd/
sdk.py plan --target SF32LB52JUD6                         # Check a part-only configuration
sdk.py set-target --reset
cd ../..
```

The [minimal application](../examples/minimal/) uses no board-specific libraries. The exact part and the Nano profile use SRAM. Selecting SF32LB57-LCD enables NOR XIP by default. The local selection in `.sdk-target` keeps `product.yaml` intact. Check [target compatibility](build-and-configuration.md#select-a-board-or-part) before switching an application with board-specific dependencies.

To see output on a board, start from the [`hello` example](../examples/hello/). It logs through the [UART console](logging.md#uart-console) and shows the free [heap](runtime-and-memory.md#default-heap), and it runs on SF32LB57-LCD, SF32LB52-LCD and Mosaico. Programming replaces the firmware in NOR.

```sh
export PORT=/dev/cu.wchusbserialXXXXXXXX      # USB-UART device of the board
cd examples/hello
sdk.py set-target mosaico                     # Or sf32lb52-lcd. SF32LB57-LCD is the default
sdk.py flash --port "$PORT" --monitor         # Program and show the output. Ctrl-C quits
cd ../..
```

From the SDK root, name an example or supply a project directory with `-C`. Every example under `examples/` can be inspected, configured, and built without physical hardware.

```sh
# Inspect resolved images, memory layout, and resource ownership
sdk.py plan freertos
sdk.py plan dual --json

# Preview a configuration override without modifying product.yaml
sdk.py menu bare --set app.pulse.spare.enabled=true

# Build firmware images
sdk.py build freertos
sdk.py build sf32lb57_lcd_gatt
sdk.py -C examples/minimal build --target nano

# Run a virtual board product in QEMU
sdk.py run freertos

# Execute the complete offline verification suite
sdk.py verify
```

### Choose where the application runs

For a board with a bootable NOR profile, the SDK builds an execute-in-place (XIP) application with its matching bootloader and flash table. Use `--mode sram` for one volatile build. For example, these commands keep both versions of the same LVGL application in the project.

```sh
cd examples/sf32lb57_lcd_lvgl
sdk.py build
sdk.py -B build/sram build --mode sram
sdk.py flash --dry-run
cd ../..
```

`sdk.py flash --dry-run` rebuilds and verifies the default XIP set without opening a port. See [boot modes](build-and-configuration.md#select-the-boot-mode) for supported combinations and [flash and boot](flash-and-boot.md#build-one-sf32lb57-lcd-application-in-both-modes) for the two memory maps.

### Build for debugging

Every ELF includes full debug information. Firmware builds for size by default, so the debugger can skip lines or report variables as optimized out. Add `--build-type debug` to compile with `-Og` for predictable stepping. See [build types](build-and-configuration.md#select-the-build-type) for code size and GDB source paths.

```sh
sdk.py build freertos --build-type debug
```

### Build outputs

Look in the project's `build/` directory beside `product.yaml`. For example, `sdk.py build freertos` writes to `examples/freertos/build/`, and `sdk.py build ../my_project` writes to `../my_project/build/`. To keep another configuration separately, pass [`-B PATH` or `--build-dir PATH`](build-and-configuration.md#firmware-output-directory) before the command.

| File | Contents |
| --- | --- |
| `firmware.plan.json` | Resolved configuration, memory layout and resource ownership |
| `firmware_<image>.elf` | Linked image with symbols, source lines and variable information for the [debugger](#build-for-debugging) |
| `<image>.bin` | Raw, unpadded binary for that image |
| `firmware.bin` and `firmware.manifest.json` | Fixed-slot bundle and SHA-256 manifest for SRAM and virtual products |
| `ftab.bin`, `bootloader.bin`, `flash.json` and `generated/ptab.yaml` | ROM flash table, second-stage bootloader, programming manifest and effective partition table for [XIP builds](flash-and-boot.md#nor-product-and-programming-manifest) |

The build also writes `build/compile_commands.json` at the workspace root, so that clangd and other [editors](build-and-configuration.md#editor-support) resolve headers and symbols.

### Inspect and clean build files

Use `sdk.py cache info` to inspect the paths and sizes of the workspace cache and global Bazel download cache. Add `--json` for scripts. Bazel keeps intermediate files such as `.o` files under `.sdk/bazel/` at the workspace root, next to `MODULE.bazel`. The SDK examples share this directory. Each standalone project has its own.

Use `sdk.py clean` to remove the project's published firmware while retaining the cache for the next build. For a separate output, pass the same `-B` used for that build, for example `sdk.py -B build/sram clean`.

**`sdk.py fullclean` also clears the shared Bazel state.** In the SDK root with no project argument, it clears only the workspace state. See [workspace cache and cleanup](build-and-configuration.md#workspace-cache-and-cleanup) for details.

## Creating a Standalone Project

Use `sdk.py init <path> [--example <name> | --part <part>]` with a destination that does not yet exist. Each product under [`examples/`](../examples/) is a starting point. Select one by directory name to inherit its hardware target, runtime and application images. Run `sdk.py init --help` to list the available names or browse the [example catalog](../README.md#example-catalog).

The generated project inherits the SDK's [`.python-version`](../.python-version) and sets the same Python minor version as the default Bazel toolchain in `MODULE.bazel`. The host environment and Bazel can use different patch releases within that minor version.

### Run the Default FreeRTOS Project in QEMU

```sh
sdk.py init ../my_project
cd ../my_project
sdk.py plan
sdk.py build
sdk.py run
```

The default example is [`freertos`](../examples/freertos/) on the virtual `lab` board. Edit the project's `main.c` and `product.yaml` to change the application and its configuration. Your edits stay in the new project.

The project's [`deps.MODULE.bazel`](../examples/freertos/deps.MODULE.bazel) lets you [select a FreeRTOS source](build-and-configuration.md#third-party-sources). Leave the selections commented to use the SDK release. To try a kernel checkout next to the project, uncomment `freertos.local(path = "../FreeRTOS-Kernel")` and rebuild.

The default project also includes [two presets](../examples/freertos/configs/). Run these commands inside the project to compare the edge trace with the quieter release preset.

```sh
sdk.py run --preset debug
sdk.py run --preset release
```

To build only, use `sdk.py build --preset release`. The preset selection lasts for one command. See [Project Presets](build-and-configuration.md#project-presets) for the YAML format and how to choose a default.

### Start with a chip part number

```sh
sdk.py init ../my_chip --part SF32LB52JUD6
sdk.py plan ../my_chip
sdk.py build ../my_chip
```

When targeting an exact part, the [minimal template](../examples/minimal/) uses SRAM, bare-metal startup and `sf_app_main()`. The application returns a status that a debugger can read in `sf_exit_status`. Supply the handoff clock and load the ELF with a suitable debugger. This template opens no devices. The [direct example](../examples/direct/) uses [Pinmux](pinmux.md) to drive PA41 from a part-only application. See [Hardware & Silicon](hardware-and-silicon.md#choose-a-part-or-a-board) for supported targets and optional libraries.

### Choose a Different Example

```sh
# Explore a local component with a logical output claim and generated C bindings
sdk.py init ../my_instrument --example gate
sdk.py run ../my_instrument

# Build a NOR XIP GATT peripheral for SF32LB57-DevKit-LCD
sdk.py init ../my_gatt --example sf32lb57_lcd_gatt
cd ../my_gatt
sdk.py plan
bazel build //:firmware
sdk.py flash --dry-run
```

The project includes the example's supporting files. For instance, [`gate`](../examples/gate/) provides [a local component](build-and-configuration.md#authoring-custom-components), [`sf32lb57_lcd_gatt`](../examples/sf32lb57_lcd_gatt/) includes `defs.bzl`, a `bonds` preset and a `ptab.overlay.yaml` for its settings partition, and examples with a `testcase.yaml` keep their test definitions.

Each project has its own `BUILD.bazel` and `MODULE.bazel`. Bzlmod resolves the SDK dependency through a relative `local_path_override` pointing to the SDK checkout. Windows projects on a different drive use an absolute SDK path. If you move the project or SDK, update that path in the project's `MODULE.bazel`. Inside the project, `sdk.py build` builds `//:firmware`. For native Bazel commands, use the [workspace root and its Bazel configuration](build-and-configuration.md#workspace-cache-and-cleanup). These commands ignore `.sdk-target` and use the manifest's hardware default unless [configured explicitly](build-and-configuration.md#product-resolution-bazelplanbzl).

For a display project, choose [`sf32lb57_lcd_lvgl`](../examples/sf32lb57_lcd_lvgl/) for QSPI with the SDK's default LVGL header or [`sf32lb57_lcd_lvgl_dpi`](../examples/sf32lb57_lcd_lvgl_dpi/) for DPI with an editable `config/lv_conf.h`. Both projects support [choosing one LVGL source for the project and a header per image](display.md#configure-lvgl). In the standalone DPI project, edit [`deps.MODULE.bazel`](../examples/sf32lb57_lcd_lvgl_dpi/deps.MODULE.bazel) to try an SDK release, an archive or a local checkout.
