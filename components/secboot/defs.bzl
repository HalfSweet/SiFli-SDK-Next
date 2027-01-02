"""Bazel rules for SF32LB57x AES-256-CMAC secure boot image signing."""

_DEFAULT_KEY = Label("//components/secboot:sf32lb57x_dev_root_key")
_SIGN_TOOL = Label("//components/secboot:sign")
_MAX_BLOCK_SIZE = 2013

def _declare_output(ctx):
    filename = ctx.attr.out or (ctx.label.name + ".bin")
    return ctx.actions.declare_file(filename)

def _cmac_sign_dfu_impl(ctx):
    output = _declare_output(ctx)
    args = ctx.actions.args()
    args.add("sign-dfu")
    args.add(ctx.file.src)
    args.add(output)
    args.add("--key", ctx.file.key)
    args.add("--block-size", str(ctx.attr.block_size))
    args.add("--flags", str(ctx.attr.flags))
    ctx.actions.run(
        mnemonic = "SecbootSignDfu",
        progress_message = "Signing DFU image %{label}",
        executable = ctx.executable._sign,
        inputs = [ctx.file.src, ctx.file.key],
        outputs = [output],
        arguments = [args],
    )
    return [DefaultInfo(files = depset([output]))]

_cmac_sign_dfu = rule(
    implementation = _cmac_sign_dfu_impl,
    attrs = {
        "src": attr.label(mandatory = True, allow_single_file = True),
        "key": attr.label(default = _DEFAULT_KEY, allow_single_file = True),
        "block_size": attr.int(default = 512),
        "flags": attr.int(default = 1),
        "out": attr.string(default = ""),
        "_sign": attr.label(default = _SIGN_TOOL, executable = True, cfg = "exec"),
    },
)

def _cmac_append_sign_impl(ctx):
    output = _declare_output(ctx)
    args = ctx.actions.args()
    args.add("sign-append")
    args.add(ctx.file.src)
    args.add(output)
    args.add("--key", ctx.file.key)
    ctx.actions.run(
        mnemonic = "SecbootAppendCmac",
        progress_message = "Appending CMAC signature %{label}",
        executable = ctx.executable._sign,
        inputs = [ctx.file.src, ctx.file.key],
        outputs = [output],
        arguments = [args],
    )
    return [DefaultInfo(files = depset([output]))]

_cmac_append_sign = rule(
    implementation = _cmac_append_sign_impl,
    attrs = {
        "src": attr.label(mandatory = True, allow_single_file = True),
        "key": attr.label(default = _DEFAULT_KEY, allow_single_file = True),
        "out": attr.string(default = ""),
        "_sign": attr.label(default = _SIGN_TOOL, executable = True, cfg = "exec"),
    },
)

def cmac_sign_dfu_image(
        name,
        src,
        key = _DEFAULT_KEY,
        block_size = 512,
        flags = 1,
        out = None,
        **kwargs):
    """Sign a binary into an SF32LB57x AES-256-CMAC DFU image.

    Args:
        name: Target name. Output defaults to ``<name>.bin``.
        src: Single input binary target.
        key: 32-byte AES-256 root key file target. Defaults to the SF32LB57x
            Boot ROM development root key (``SECEN == 0``).
        block_size: Body chunk size in bytes (1..2013, default 512).
        flags: 16-bit DFU header flags field (0..65535, default 1).
        out: Optional output filename inside the package.
        **kwargs: Common rule attributes such as visibility and testonly.
    """
    if block_size < 1 or block_size > _MAX_BLOCK_SIZE:
        fail("block_size must be in 1..{}, got {}".format(_MAX_BLOCK_SIZE, block_size))
    if flags < 0 or flags > 65535:
        fail("flags must be in 0..65535, got {}".format(flags))
    _cmac_sign_dfu(
        name = name,
        src = src,
        key = key,
        block_size = block_size,
        flags = flags,
        out = out or "",
        **kwargs
    )

def cmac_append_sign(
        name,
        src,
        key = _DEFAULT_KEY,
        out = None,
        **kwargs):
    """Append a 16-byte AES-256-CMAC tag to a binary image.

    Args:
        name: Target name. Output defaults to ``<name>.bin``.
        src: Single input binary target.
        key: 32-byte AES-256 root key file target. Defaults to the SF32LB57x
            Boot ROM development root key (``SECEN == 0``).
        out: Optional output filename inside the package.
        **kwargs: Common rule attributes such as visibility and testonly.
    """
    _cmac_append_sign(
        name = name,
        src = src,
        key = key,
        out = out or "",
        **kwargs
    )
