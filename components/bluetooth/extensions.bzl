"""Shared HCI and host sources pinned by SiFli-SDK 32afb7f63."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

_VERSION = "a057d208d7395567ed1bd8cbca8d29cc9b5df255"

bluetooth = source_extension(
    component = "SiFli-Bluetooth",
    repo = "sifli_bluetooth",
    default_version = _VERSION,
    build_file = Label("//components/bluetooth:sifli.BUILD.bazel"),
    releases = {
        _VERSION: pinned_archive(
            url = "https://codeload.github.com/OpenSiFli/SiFli-Bluetooth/tar.gz/" + _VERSION,
            sha256 = "f919663cb800744fe2999307cc1208648bdf37b23d2db0e401fb51b54837bf1a",
            strip_prefix = "SiFli-Bluetooth-" + _VERSION,
            type = "tar.gz",
            patches = [
                Label("//components/bluetooth:hci.patch"),
                Label("//components/ble_host:host.patch"),
            ],
        ),
    },
)
