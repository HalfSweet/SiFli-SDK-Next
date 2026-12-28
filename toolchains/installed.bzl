"""Expose immutable SDK toolchain installations to each Bazel workspace."""

load("//bazel:sources.bzl", "patch_local_source")

_MANIFEST = Label("//tools:tools.json")
_METADATA = [".sifli.json", "BUILD", "BUILD.bazel", "MODULE.bazel", "REPO.bazel", "WORKSPACE", "WORKSPACE.bazel"]

def _installed_impl(ctx):
    tool = ctx.attr.tool
    host = ctx.attr.host
    release = json.decode(ctx.read(_MANIFEST))["tools"][tool]
    version = release["version"]
    if ctx.attr.version and ctx.attr.version != version:
        fail("Unknown {} release {}. Choose {}".format(tool.capitalize(), ctx.attr.version, version))
    digest = release["assets"][host]["sha256"]
    home = ctx.getenv("SIFLI_SDK_TOOLS_PATH")
    if not home:
        user = ctx.getenv("USERPROFILE" if ctx.os.name.startswith("windows") else "HOME")
        if not user:
            fail("Set SIFLI_SDK_TOOLS_PATH or source the SDK environment")
        home = user + "/.sifli"
    source = ctx.workspace_root.get_child(
        home,
        "next/toolchains",
        host,
        "{}-{}-{}".format(tool, version, digest[:12]),
    )
    marker = source.get_child(".sifli.json")
    ctx.watch(marker)
    metadata = json.decode(ctx.read(marker), default = {}) if marker.exists else {}
    if type(metadata) != "dict" or metadata.get("sha256") != digest:
        install = ".\\install.ps1" if ctx.os.name.startswith("windows") else "./install.sh"
        fail("Missing or damaged {} {} at {}. Run {}{} in the SDK directory.".format(
            tool,
            version,
            source,
            install,
            " --with-atfe" if tool == "atfe" else "",
        ))

    if ctx.attr.patches:
        patch_local_source(ctx, source)
        return

    # Bazel owns the overlay and repository metadata. The installer owns the contents.
    for child in source.readdir():
        if child.basename not in _METADATA:
            ctx.symlink(child, child.basename)
    ctx.symlink(ctx.attr.build_file, "BUILD.bazel")

installed_toolchain = repository_rule(
    implementation = _installed_impl,
    attrs = {
        "tool": attr.string(mandatory = True),
        "host": attr.string(mandatory = True),
        "version": attr.string(),
        "build_file": attr.label(mandatory = True, allow_single_file = True),
        "patches": attr.label_list(allow_files = True),
    },
    local = True,
)

# Bazel resolves the execution platform before it requests a compiler repository.
_HOSTS = {
    "linux_aarch64": "linux-arm64",
    "linux_x86_64": "linux-x86_64",
    "macos_aarch64": "darwin-arm64",
    "macos_x86_64": "darwin-x86_64",
    "windows_x86_64": "windows-x86_64",
}

COMPILERS = {
    "gcc": struct(
        prefix = "sifli_gcc_",
        hosts = _HOSTS,
        build_file = Label("//toolchains:gnu.BUILD.bazel"),
    ),
    "atfe": struct(
        prefix = "arm_atfe_",
        hosts = {k: v for k, v in _HOSTS.items() if not k.startswith("windows")},
        build_file = Label("//toolchains:atfe.BUILD.bazel"),
    ),
}

def _compilers_impl(ctx):
    for tool, compiler in COMPILERS.items():
        for platform, host in compiler.hosts.items():
            installed_toolchain(
                name = compiler.prefix + platform,
                tool = tool,
                host = host,
                build_file = compiler.build_file,
            )
    return ctx.extension_metadata(reproducible = True)

compilers = module_extension(implementation = _compilers_impl)
