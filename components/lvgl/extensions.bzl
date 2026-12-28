"""Source selection for the SDK's LVGL port."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

def _release(version, sha256, extra_patches = []):
    return pinned_archive(
        url = "https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v" + version,
        sha256 = sha256,
        type = "tar.gz",
        strip_prefix = "lvgl-" + version,
        patches = [Label("//components/lvgl:tlsf.patch")] + extra_patches,
    )

lvgl = source_extension(
    component = "LVGL",
    repo = "lvgl_src",
    default_version = "9.4.0",
    build_file = Label("//components/lvgl:upstream.BUILD.bazel"),
    releases = {
        "9.3.0": _release(
            "9.3.0",
            "4933becfd3603b29158a5d04138139582836ef2bc17beb6c39dccda9cb0d32e7",
            extra_patches = [Label("//components/lvgl:blend-9.3.patch")],
        ),
        "9.4.0": _release("9.4.0", "932c864de98431b38c5758a87f1de12bbee7b76943b8312bcf13d2f29ac14627"),
    },
)
