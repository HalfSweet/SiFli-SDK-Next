"""RTX5 kernel with per-thread Picolibc TLS support."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "5.9.1"

rtx5 = source_extension(
    component = "CMSIS-RTX",
    repo = "cmsis_rtx",
    default_version = _VERSION,
    build_file = Label("//components/rtx5:kernel.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/ARM-software/CMSIS-RTX/tar.gz/refs/tags/v" + _VERSION,
            sha256 = "0d97b4e0c92ab8b4fbadf0bee7f59fb0e071419b9be8b28f9d6dc49dc75612ce",
            strip_prefix = "CMSIS-RTX-" + _VERSION,
            type = "tar.gz",
            patches = [Label("//components/rtx5:picolibc.patch")],
        ),
    },
)
