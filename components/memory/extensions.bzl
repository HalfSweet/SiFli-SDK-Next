"""TLSF allocator used by the SDK heap. LVGL has a separate built-in allocator."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "046e3031054492dde4d9ff4b2e2e4a2bc61afdc4"

tlsf = source_extension(
    component = "TLSF",
    repo = "tlsf",
    default_version = _VERSION,
    build_file = Label("//components/memory:tlsf.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/mattconte/tlsf/tar.gz/" + _VERSION,
            sha256 = "ea7938ce6c613ac5b45989a5070b81c7e33ab3e9a4eb9f3d13349ed503002d51",
            strip_prefix = "tlsf-" + _VERSION,
            type = "tar.gz",
            patches = [Label("//components/memory:tlsf.patch")],
        ),
    },
)
