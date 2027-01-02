"""Compress images and animations for the EZIP decoder."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")

_CPUS = 4

def _resources(_os, _inputs):
    return {"cpu": _CPUS}

def _ezip_image_impl(ctx):
    args = ctx.actions.args()
    args.add(ctx.attr.format, format = "--format=%s")
    args.add(ctx.attr.window, format = "--window=%s")
    args.add(ctx.attr.block_rows, format = "--block-rows=%s")
    args.add(ctx.attr.effort, format = "--effort=%s")
    args.add(_CPUS, format = "--threads=%s")
    if ctx.attr.clear_transparent:
        args.add("--clear-transparent")
    if ctx.attr.sequence:
        args.add(ctx.attr.sequence, format = "--sequence=%s")
        args.add(ctx.attr.delay_ms, format = "--delay=%s")
        args.add(ctx.attr.plays, format = "--plays=%s")
    args.add(ctx.outputs.source, format = "--source=%s")
    args.add(ctx.outputs.header, format = "--header=%s")
    args.add_all(ctx.files.srcs)
    ctx.actions.run(
        executable = ctx.executable._compile,
        arguments = [args],
        inputs = ctx.files.srcs,
        outputs = [ctx.outputs.source, ctx.outputs.header],
        mnemonic = "EzipCompress",
        progress_message = "Compressing %{label}",
        resource_set = _resources,
    )

_ezip_image = rule(
    implementation = _ezip_image_impl,
    attrs = {
        "block_rows": attr.int(),
        "clear_transparent": attr.bool(),
        "delay_ms": attr.int(),
        "effort": attr.int(values = [1, 2, 3]),
        "format": attr.string(),
        "header": attr.output(mandatory = True),
        "plays": attr.int(),
        "sequence": attr.string(),
        "source": attr.output(mandatory = True),
        "srcs": attr.label_list(
            allow_files = [".gif", ".png"],
            mandatory = True,
        ),
        "window": attr.int(),
        "_compile": attr.label(
            cfg = "exec",
            default = "//components/ezip:compile",
            executable = True,
        ),
    },
)

def _compress(name, base, **kwargs):
    _ezip_image(
        name = name,
        source = base + ".ezip.c",
        header = base + ".ezip.h",
        window = select({
            Label("//components/soc/sf32lb52x"): 8192,
            Label("//components/soc/sf32lb58x"): 8192,
            "//conditions:default": 2048,
        }),
        visibility = ["//visibility:private"],
        **kwargs
    )

def _library(name, bases, **kwargs):
    cc_library(
        name = name,
        srcs = [base + ".ezip.c" for base in bases],
        hdrs = [base + ".ezip.h" for base in bases],
        strip_include_prefix = ".",
        deps = [Label("//components/ezip:info")],
        **kwargs
    )

def ezip_images(
        name,
        srcs,
        format = "auto",
        block_rows = 0,
        effort = 2,
        clear_transparent = False,
        **kwargs):
    """Compress PNG and GIF files into a C library.

    A file icons/play.png gives the header icons/play.ezip.h, which declares the
    array ezip_play for sf_ezip_decode(). GIF files and PNG files with frames give
    an animation for sf_ezip_decode_frame(). The compression is lossless, except
    for the conversion to RGB565.

    Args:
        name: The C library to depend on.
        srcs: PNG and GIF files of this package. Each stem is a C identifier.
        format: Format of the decoded pixels: rgb565, argb8565, rgb888, argb8888,
            l8, a8, al88 or auto for the smallest one that keeps every pixel.
        block_rows: A power of two lets the decoder skip to the block of an area. 0
            gives the smallest images. Animations take only 0.
        effort: 1 is quick, 2 is the default and 3 searches longest.
        clear_transparent: Drop the color of fully transparent pixels.
        **kwargs: Common attributes of the library, such as visibility.
    """
    bases = []
    for src in srcs:
        base = src.removesuffix(".png").removesuffix(".gif")
        if base == src:
            fail("%s: ezip_images takes PNG and GIF files" % src)
        bases.append(base)
        _compress(
            name = "%s_%s" % (name, base.replace("/", "_")),
            base = base,
            srcs = [src],
            format = format,
            block_rows = block_rows,
            effort = effort,
            clear_transparent = clear_transparent,
        )
    _library(name, bases, **kwargs)

def ezip_animation(
        name,
        srcs,
        delay_ms,
        plays = 0,
        format = "auto",
        effort = 2,
        clear_transparent = False,
        **kwargs):
    """Compress a sequence of PNG files into a C library with one animation.

    The name run gives the header run.ezip.h, which declares the array ezip_run
    for sf_ezip_decode_frame().

    Args:
        name: The C library to depend on and the name of the array.
        srcs: One PNG file for each frame, in this order and all of the same size.
        delay_ms: Time of each frame in milliseconds.
        plays: How often the animation plays. 0 repeats it forever.
        format: As for ezip_images().
        effort: As for ezip_images().
        clear_transparent: As for ezip_images().
        **kwargs: Common attributes of the library, such as visibility.
    """
    _compress(
        name = name + "_frames",
        base = name,
        srcs = srcs,
        sequence = name,
        delay_ms = delay_ms,
        plays = plays,
        format = format,
        effort = effort,
        clear_transparent = clear_transparent,
    )
    _library(name, [name], **kwargs)
