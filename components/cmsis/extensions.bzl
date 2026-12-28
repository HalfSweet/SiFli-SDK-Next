"""CMSIS headers, RTOS2 SysTick support and the lab semihost interface."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "6.4.0"

cmsis = source_extension(
    component = "CMSIS-Core",
    repo = "cmsis_core",
    default_version = _VERSION,
    build_file = Label("//components/cmsis:cmsis.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/ARM-software/CMSIS_6/tar.gz/refs/tags/v" + _VERSION,
            sha256 = "3f8ccae0c7f8ec2e1db2b671ddd1f5d97f5b42558ca7b15fff337c43d813fa02",
            strip_prefix = "CMSIS_6-" + _VERSION,
            type = "tar.gz",
        ),
    },
)
