"""Prebuilt Arm sysroot shared by GCC and ATfE. The local root contains include/ and lib/."""

load("//bazel:sources.bzl", "source_extension")
load(":installed.bzl", "installed_toolchain")

def _installed_release(name, version, build_file, patches):
    if version == "":
        fail("Expected a nonempty Picolibc release version")
    installed_toolchain(
        name = name,
        tool = "picolibc",
        host = "any",
        version = version,
        build_file = build_file,
        patches = patches,
    )

picolibc = source_extension(
    component = "Picolibc",
    repo = "picolibc",
    build_file = Label("//toolchains:picolibc.BUILD.bazel"),
    installed_release = _installed_release,
)
