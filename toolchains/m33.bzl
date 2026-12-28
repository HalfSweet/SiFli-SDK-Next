"""Cortex-M33 calling conventions shared by both compilers and link drivers."""

load("@bazel_skylib//rules/directory:directory.bzl", "directory")
load("@rules_cc//cc/toolchains:args.bzl", "cc_args")
load("@rules_cc//cc/toolchains:tool_map.bzl", "cc_tool_map")
load("@rules_cc//cc/toolchains:toolchain.bzl", "cc_toolchain")

M33_ABIS = {
    "aapcs_vfp": ["-mfpu=fpv5-sp-d16", "-mfloat-abi=hard"],
    "aapcs_soft": ["-mfloat-abi=soft"],
}

def declare_m33(name, compiler, repository, execution):
    """Match a compiler and execution platform before fetching the tools."""
    for abi in M33_ABIS:
        native.toolchain(
            name = name + "_" + abi,
            exec_compatible_with = execution,
            target_compatible_with = [
                "@platforms//os:none",
                "@platforms//cpu:armv8-m",
                "//components/arch/arm:cortex_m33",
                "//components/arch/arm:" + abi,
            ],
            target_settings = [":use_" + compiler],
            toolchain = repository + "//:m33_" + abi,
            toolchain_type = "@bazel_tools//tools/cpp:toolchain_type",
        )

def m33_toolchains(compiler, driver, builtin_headers, driver_args = [], compile_args = []):
    """Define both calling conventions in the selected compiler archive."""
    cc_tool_map(
        name = "tools",
        tools = {
            "@rules_cc//cc/toolchains/actions:assembly_actions": driver,
            "@rules_cc//cc/toolchains/actions:c_compile": driver,
            "@rules_cc//cc/toolchains/actions:cpp_compile_actions": driver,
            "@rules_cc//cc/toolchains/actions:link_actions": driver,
            "@rules_cc//cc/toolchains/actions:ar_actions": ":ar",
            "@rules_cc//cc/toolchains/actions:objcopy_embed_data": ":objcopy",
            "@rules_cc//cc/toolchains/actions:strip": ":strip",
        },
    )

    [cc_args(
        name = "target_" + abi,
        actions = [
            "@rules_cc//cc/toolchains/actions:compile_actions",
            "@rules_cc//cc/toolchains/actions:link_actions",
        ],
        args = driver_args + ["-mcpu=cortex-m33", "-mthumb"] + flags,
    ) for abi, flags in M33_ABIS.items()]

    directory(
        name = "builtin_headers",
        srcs = native.glob([builtin_headers + "/**"]),
    )

    headers = Label("@picolibc//:headers")
    cc_args(
        name = "compile",
        actions = ["@rules_cc//cc/toolchains/actions:compile_actions"],
        args = compile_args + [
            "-nostdinc",
            "-isystem",
            "{pico}/include",
            "-isystem",
            "{compiler}/" + builtin_headers,
            "-ftls-model=local-exec",
            "-ffreestanding",
            "-ffunction-sections",
            "-fdata-sections",
            # Debug sections stay in the ELF and occupy no target memory.
            "-g3",
            "-Wall",
            "-Wextra",
        ],
        format = {"pico": headers, "compiler": ":builtin_headers"},
        data = [headers, ":builtin_headers"],
    )

    # Firmware has no unwinder or C++ runtime library. Startup runs constructors
    # and //components/cxx supplies the remaining ABI entry points.
    cc_args(
        name = "compile_cxx",
        actions = ["@rules_cc//cc/toolchains/actions:cpp_compile_actions"],
        args = ["-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics"],
    )

    # Target copts follow these flags and keep their own optimization level.
    cc_args(
        name = "optimize",
        actions = ["@rules_cc//cc/toolchains/actions:compile_actions"],
        args = select({
            Label("//toolchains:debug"): ["-Og"],
            "//conditions:default": ["-Os"],
        }),
    )

    [cc_args(
        name = "link_" + abi,
        actions = ["@rules_cc//cc/toolchains/actions:link_actions"],
        args = [
            "-nostartfiles",
            "-L{pico}",
            "-Wl,--gc-sections",
            "-Wl,--build-id=none",
        ],
        format = {"pico": Label("@picolibc//:" + abi)},
        data = [Label("@picolibc//:" + abi)],
    ) for abi in M33_ABIS]

    features = ["@rules_cc//cc/toolchains/args:experimental_replace_legacy_action_config_features"]

    [cc_toolchain(
        name = "m33_" + abi,
        args = [":target_" + abi, ":compile", ":compile_cxx", ":optimize", ":link_" + abi],
        compiler = compiler,
        cpu = "arm",
        enabled_features = features,
        known_features = features,
        target_system_name = "arm-none-eabi",
        tool_map = ":tools",
    ) for abi in M33_ABIS]
