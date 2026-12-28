"""Embed a selected Bluetooth ROM extension in its host image."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")

def _bytes_impl(ctx):
    out = ctx.actions.declare_file("generated/" + ctx.label.name + ".inc")
    ctx.actions.run(
        mnemonic = "ControllerBytes",
        executable = ctx.executable._pack,
        inputs = [ctx.file.image],
        outputs = [out],
        arguments = ["--c-include", ctx.file.image.path, out.path],
    )
    return [DefaultInfo(files = depset([out]))]

_controller_bytes = rule(
    implementation = _bytes_impl,
    attrs = {
        "image": attr.label(allow_single_file = True, mandatory = True),
        "_pack": attr.label(default = "//tools:pack", executable = True, cfg = "exec"),
    },
)

def embed_controller(name, plan, host = "app"):
    """Build the host-side loader from the ROM image assigned to this application."""
    images = [
        key
        for key, image in plan["images"].items()
        if image.get("rom") == "bluetooth" and image.get("embedded_in") == host
    ]
    if len(images) != 1:
        fail("{} requires one Bluetooth ROM image".format(host))
    _controller_bytes(
        name = "controller_bytes",
        image = ":" + images[0],
    )
    cc_library(
        name = name,
        srcs = [
            ":controller_bytes",
            Label("//components/ble_controller:host/boot.c"),
        ],
        hdrs = [Label("//components/ble_controller:host/boot.h")],
        includes = ["generated"],
        deps = [
            Label("//components/log:api"),
            Label("//components/ble_controller:controller"),
        ],
    )
