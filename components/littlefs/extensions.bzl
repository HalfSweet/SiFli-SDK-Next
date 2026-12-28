"""Source selection for the SDK's littlefs port."""

load("//bazel:sources.bzl", "pinned_archive", "source_extension")

littlefs = source_extension(
    component = "littlefs",
    repo = "littlefs",
    default_version = "2.11.2",
    build_file = Label("//components/littlefs:upstream.BUILD.bazel"),
    releases = {
        "2.11.2": pinned_archive(
            url = "https://codeload.github.com/littlefs-project/littlefs/tar.gz/refs/tags/v2.11.2",
            sha256 = "47048bf9b90fda041467ea581ae2f8bfc90aa233082d2ddedcfec5a5073cad47",
            type = "tar.gz",
            strip_prefix = "littlefs-2.11.2",
        ),
    },
)
