# Contributing to SiFli SDK Next

Thank you for your interest in contributing to **SiFli SDK Next**. This guide covers setting up a development environment, code style, commit conventions, and verification expectations.

## Development Setup

1. Install Git, [uv](https://docs.astral.sh/uv/getting-started/installation/) and a host C/C++ compiler.
2. Install `clang-format` 23.1.2 for formatting C/C++ source files, for example with `uv tool install clang-format==23.1.2`. Other major versions format some files differently.
3. Optionally install `qemu-system-arm` to run the virtual board test suite locally.
4. Initialize and activate the SDK environment:

```sh
./install.sh
source ./export.sh
```

The installer provides GCC and Picolibc. On Linux and macOS, run `./install.sh --with-atfe` to add Clang and `./install.sh --check --with-atfe` to verify both toolchains offline. See [Getting Started](docs/getting-started.md) for Windows PowerShell commands, shared installation paths, offline caching and mirror configuration.

## Code Style & Formatting

### C and C++

All C and C++ files (`*.c`, `*.cc`, `*.h`) must conform to the repository [`.clang-format`](.clang-format) rules:

- Base style: LLVM
- Indentation: 4 spaces
- Column limit: 100 characters
- Braces: Linux style
- Include ordering: Preserved (`SortIncludes: Never`)
- Consecutive macro alignment enabled

Format all modified files before committing:

```sh
clang-format -i path/to/file.c path/to/file.h
```

Verify formatting without modifying files:

```sh
clang-format --dry-run --Werror path/to/file.c path/to/file.h
```

[`.clang-format-ignore`](.clang-format-ignore) lists the vendor sources that keep their upstream layout.

Firmware code must compile cleanly with `-Wall -Wextra` against Picolibc 1.8.12 under Arm GCC 14.2.1 and ATfE Clang 23.1.0.

### Python and Bazel

- Python code targets Python 3.14 with a 100-character line limit (`[tool.ruff]` in [`pyproject.toml`](pyproject.toml)). [`ruff.toml`](ruff.toml) selects the lint rules. Check them with `uvx ruff@0.14.10 check tools tests sdk.py`.
- Dependencies are locked in [`uv.lock`](uv.lock) and exported to [`tools/requirements.txt`](tools/requirements.txt) for Bazel Python actions.
- Keep `BUILD.bazel` targets explicit about `visibility` and `target_compatible_with`.

### Managed tools

In [`tools/tools.json`](tools/tools.json), each list in `profiles` names entries in `tools`. Use `kind` to distinguish a single host `executable` from a `toolchain` directory. Each entry in `assets` supplies a download URL and SHA-256 digest for one host. Picolibc uses the shared `any` asset.

The installer expands `{version}` in `url` and `strip_prefix` using [`.bazelversion`](.bazelversion) for Bazel and the tool's `version` field for other tools. When updating Bazel, change the version only in `.bazelversion` and refresh its per-host checksums in `tools/tools.json`. Run the [installer tests](tests/test_sdk_env.py) and [shared toolchain tests](docs/testing.md#shared-toolchain-tests) after changing the manifest.

## Commit Convention

This project follows [Conventional Commits 1.0.0](https://www.conventionalcommits.org/):

```text
<type>(<scope>): <concise imperative summary>
```

Examples:

- `feat(spi_master): add circular DMA streaming API`
- `fix(uart_driver): preserve valid prefix on framing error`
- `docs(architecture): document linker list generation`
- `test(memory): add cross-pool realloc alignment cases`
- `build(toolchains): update Picolibc sysroot archive`

Common types: `feat`, `fix`, `docs`, `refactor`, `perf`, `test`, `build`, `ci`, `style`, `chore`.

Always run `clang-format` on changed C/C++ files and verify tests pass before creating a commit.

## Adding Components, Boards, or Examples

- **New Component**: Place under `components/<name>/` with a `BUILD.bazel`, optional `component.yaml` contract, optional `bindings.bzl` C generator, and host-runnable `cc_test` coverage whenever logic is hardware-independent. Document it in [`docs/components.md`](docs/components.md).
- **New boards** use one package at `components/boards/<board>/`. Provide a [board profile](components/boards/sf32lb57-lcd/board.yaml) and reuse an existing SoC profile when possible. In [`BUILD.bazel`](components/boards/sf32lb57-lcd/BUILD.bazel), define a public constraint value named after the board and separate `cc_library` targets for optional C helpers. Link helpers explicitly in examples. See the [board contract](docs/hardware-and-silicon.md#choose-a-part-or-a-board). A board used by a single product can stay in [that project](docs/build-and-configuration.md#authoring-a-project-board) with the same layout.
- **New examples** belong in `examples/<name>/` with `product.yaml`, `BUILD.bazel`, and any supporting sources, Starlark definitions, partition table, and tests. Register the product's `configure_product` repository rule in [`MODULE.bazel`](MODULE.bazel) and add it to both README catalogs.

### Check an Example as a Standalone Project

`sdk.py init` discovers directories under `examples/` that contain both `product.yaml` and `BUILD.bazel`. Load the plan from `@<name>_plan//:plan.bzl`. Use `@sifli_sdk//...` for SDK dependencies and package-relative labels such as `:defs.bzl` for example files. Supply a local `main.c` or `main.cc`, or reference a shared source such as `"@sifli_sdk//components/blink:main.c"` in `BUILD.bazel`. The CLI copies shared application sources into the new project as `main.c`.

Check that the example builds both in the SDK and as an [independent Bzlmod project](docs/getting-started.md#creating-a-standalone-project). Substitute your example name for `gate` and choose a fresh destination.

```sh
sdk.py build gate
sdk.py init ../check_gate --example gate
sdk.py build ../check_gate
```

Check that the project contains editable application sources and any local components, `defs.bzl`, `ptab.overlay.yaml`, or `testcase.yaml` that the example needs. The project's `MODULE.bazel` points to the SDK checkout through a relative `local_path_override`.

## Verification Before Submitting a Pull Request

Run the offline verification suite before opening a PR:

```sh
sdk.py verify
```

This runs:
1. Python unit tests (`python3 -m unittest discover -s tests`)
2. Bazel host C unit tests, LL header cross-compilation checks, artifact validation, and Unicorn emulation tests (`bazel test //tests:all --test_output=errors`)
3. Virtual board QEMU smoke tests (`sdk.py test run --platform lab --backend qemu --tag qemu`)

The [CI workflow](docs/testing.md#continuous-integration) repeats these checks and the lint checks for every pull request.

If your change targets physical hardware (such as `sf32lb57-lcd` drivers, PSRAM, clocking, NOR boot, or Bluetooth LE), note which hardware examples or `sdk.py test run` suites were verified on a board.

## Documentation Guidelines

- Write all documentation in English, with `README_CN.md` maintained in Simplified Chinese alongside `README.md`.
- Document capabilities, interfaces, configuration contracts, and usage directly in present tense.
- Keep examples and commands synchronized with the actual CLI and Bazel targets.

## License

By contributing to SiFli SDK Next, you agree that your contributions will be licensed under the [Apache License 2.0](LICENSE).
