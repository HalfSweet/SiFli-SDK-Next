"""Check the optimization and debug flags selected by Bazel's compilation mode."""

load("@bazel_skylib//lib:unittest.bzl", "analysistest", "asserts")

_FLAGS = {
    "dbg": ["-g3", "-Og"],
    "fastbuild": ["-g3", "-Os"],
    "opt": ["-g3", "-Os"],
}

def _build_type_test_impl(ctx):
    env = analysistest.begin(ctx)
    commands = [
        action.argv
        for action in analysistest.target_actions(env)
        if action.mnemonic == "CppCompile"
    ]
    asserts.true(env, commands, "expected a compile action")
    for argv in commands:
        asserts.true(env, "-mcpu=cortex-m33" in argv, "expected the firmware toolchain")
        asserts.equals(
            env,
            ctx.attr.flags,
            [arg for arg in argv if arg.startswith("-O") or arg.startswith("-g")],
        )
    return analysistest.end(env)

def _make(mode):
    return analysistest.make(
        _build_type_test_impl,
        attrs = {"flags": attr.string_list(default = _FLAGS[mode])},
        config_settings = {
            "//command_line_option:compilation_mode": mode,
            "//command_line_option:platforms": str(Label("//examples/direct:firmware_app_platform")),
        },
    )

_dbg_test = _make("dbg")
_fastbuild_test = _make("fastbuild")
_opt_test = _make("opt")

def build_type_test(name, target):
    """Inspect the compile actions of one firmware library in every compilation mode.

    Args:
        name: Name of the generated test suite.
        target: A cc_library compatible with the HCPU.
    """
    tests = {"dbg": _dbg_test, "fastbuild": _fastbuild_test, "opt": _opt_test}
    for mode, test in tests.items():
        test(name = name + "_" + mode, target_under_test = target, size = "small")
    native.test_suite(name = name, tests = [name + "_" + mode for mode in tests])
