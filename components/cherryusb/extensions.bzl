"""Source selection for the SDK's CherryUSB port."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "1.7.0"

cherryusb = source_extension(
    component = "CherryUSB",
    repo = "cherryusb_src",
    default_version = _VERSION,
    build_file = Label("//components/cherryusb:upstream.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/cherry-embedded/CherryUSB/tar.gz/refs/tags/v" + _VERSION,
            sha256 = "bc35b9498aebe53eee6deaebd1a815f96d24397f2945cf3dc74846f3501d7612",
            type = "tar.gz",
            strip_prefix = "CherryUSB-" + _VERSION,
            patches = [Label("//components/cherryusb:musb_ep0_dataend.patch")],
        ),
    },
)
