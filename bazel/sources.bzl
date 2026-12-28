"""Bzlmod source selection shared by SDK ports of third-party libraries."""

load("@bazel_tools//tools/build_defs/repo:http.bzl", "http_archive")
load("@bazel_tools//tools/build_defs/repo:local.bzl", "new_local_repository")

_COPY_TREE = """
import shutil
import sys

root = sys.argv[1]
skip = set(sys.argv[2:])
shutil.copytree(
    root,
    ".",
    dirs_exist_ok=True,
    ignore=lambda directory, names: skip if directory == root else (),
)
"""

def patch_local_source(ctx, source):
    """Apply the repository's BUILD overlay and patches to a private source tree."""
    if not source.is_dir:
        fail("Invalid local source directory: {}".format(source))

    # Watch the same inputs we copy. Bazel's convenience symlinks can point
    # back into the checkout and cause a cycle when watching the entire root.
    skip = []
    for child in source.readdir():
        output_link = child.basename.startswith("bazel-") and (
            not child.exists or child.realpath != source.realpath.get_child(child.basename)
        )
        if child.basename in [".git", ".sdk"] or output_link:
            skip.append(child.basename)
        elif child.is_dir:
            ctx.watch_tree(child)
        else:
            ctx.watch(child)

    # Directory symlinks would let patches modify the user's checkout.
    # Dereference them in a private copy before applying any diffs.
    uv = ctx.which("uv")
    if not uv:
        fail("Install uv to stage patched local sources")
    copy = ctx.execute([
        uv,
        "run",
        "--no-project",
        "--python",
        ctx.read(Label("//:.python-version")).strip(),
        "python",
        "-I",
        "-c",
        _COPY_TREE,
        source,
    ] + skip)
    if copy.return_code:
        fail("Cannot copy {} for patching: {}".format(source, copy.stderr))
    ctx.file("BUILD.bazel", ctx.read(ctx.attr.build_file), executable = False)
    for patch in ctx.attr.patches:
        ctx.patch(patch, strip = 1)

def _patched_local_impl(ctx):
    patch_local_source(ctx, ctx.workspace_root.get_child(ctx.attr.path))

_patched_local = repository_rule(
    implementation = _patched_local_impl,
    attrs = {
        "path": attr.string(mandatory = True),
        "build_file": attr.label(mandatory = True, allow_single_file = True),
        "patches": attr.label_list(allow_files = True),
    },
    local = True,
)

def pinned_archive(*, url, sha256, strip_prefix = "", type = "", patches = []):
    """Describe a tested upstream release and its ordered SDK patches."""
    return struct(
        url = url,
        sha256 = sha256,
        strip_prefix = strip_prefix,
        type = type,
        patches = patches,
    )

_COMMON = {
    "build_file": attr.label(),
    "patches": attr.label_list(),
}
_SOURCES = {
    "release": tag_class(attrs = _COMMON | {"version": attr.string(mandatory = True)}),
    "archive": tag_class(attrs = _COMMON | {
        "url": attr.string(mandatory = True),
        "sha256": attr.string(mandatory = True),
        "strip_prefix": attr.string(),
        "type": attr.string(),
    }),
    "local": tag_class(attrs = _COMMON | {"path": attr.string(mandatory = True)}),
}

def _selection(ctx, component):
    choice = None
    for module in ctx.modules:
        for kind in _SOURCES:
            for tag in getattr(module.tags, kind):
                if not module.is_root or choice:
                    fail("Only the root module may select one {} source (release, archive or local)".format(
                        component,
                    ))
                choice = (kind, tag)
    return choice or ("release", None)

def source_extension(*, component, repo, build_file, default_version = None, releases = None, installed_release = None):
    """Create a module extension exporting a single source repository.

    Args:
        component: Display name for diagnostics.
        repo: Name imported by the SDK's use_repo call.
        default_version: Release used when the application omits a selection.
        build_file: SDK BUILD overlay label for all source kinds.
        releases: Version strings mapped to pinned_archive records.
        installed_release: Optional repository factory for installer-managed releases.

    Returns:
        A module extension to export from the component's extensions.bzl.
    """
    def _resolve(ctx):
        kind, tag = _selection(ctx, component)
        overlay = (tag and tag.build_file) or build_file
        patches = tag.patches if tag else []
        if kind == "local":
            if not tag.path.strip():
                fail("Invalid local source directory: expected a nonempty path")
            if patches:
                _patched_local(name = repo, path = tag.path, build_file = overlay, patches = patches)
            else:
                new_local_repository(name = repo, path = tag.path, build_file = overlay)
            return

        if kind == "release":
            version = tag.version if tag else default_version
            if installed_release:
                installed_release(name = repo, version = version, build_file = overlay, patches = patches)
                return
            if version not in releases:
                fail("Unknown {} release {}. Choose from {}".format(
                    component,
                    version,
                    sorted(releases.keys()),
                ))
            archive = releases[version]
            patches = archive.patches + patches
        else:
            archive = tag

        if not archive.url.strip():
            fail("Expected a nonempty archive URL for {}".format(component))
        digest = archive.sha256.lower()
        if len(digest) != 64 or digest.strip("0123456789abcdef"):
            fail("Expected a 64-digit hexadecimal sha256 for {}".format(component))
        http_archive(
            name = repo,
            urls = [archive.url],
            sha256 = digest,
            type = archive.type,
            strip_prefix = archive.strip_prefix,
            build_file = overlay,
            patches = patches,
            patch_args = ["-p1"],
        )

    return module_extension(implementation = _resolve, tag_classes = _SOURCES)
