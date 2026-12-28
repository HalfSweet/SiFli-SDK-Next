"""FreeRTOS kernel and its Cortex-M33 non-secure port."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "11.2.0"

freertos = source_extension(
    component = "FreeRTOS",
    repo = "freertos_kernel",
    default_version = _VERSION,
    build_file = Label("//components/freertos:kernel.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/FreeRTOS/FreeRTOS-Kernel/tar.gz/refs/tags/V" + _VERSION,
            sha256 = "e148d3a442ac7652c998e0a932c4cc2a3c6abff66a3a0a96a7678c0cd092d41c",
            strip_prefix = "FreeRTOS-Kernel-" + _VERSION,
            type = "tar.gz",
        ),
    },
)
