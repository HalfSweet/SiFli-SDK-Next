"""EEMBC CoreMark workloads with the SDK log adapter."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "1.02"

coremark = source_extension(
    component = "CoreMark",
    repo = "eembc_coremark",
    default_version = _VERSION,
    build_file = Label("//components/coremark:eembc.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/eembc/coremark/tar.gz/refs/tags/v" + _VERSION,
            sha256 = "83145c1d5dcfe5416f8662a9d33a64214b279afa8eb3dd81db16b689368b4e86",
            strip_prefix = "coremark-" + _VERSION,
            type = "tar.gz",
            patches = [Label("//components/coremark:log.patch")],
        ),
    },
)
