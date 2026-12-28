"""Build the SiFli ROM table from validated partitions and linked binaries."""

def _ftab_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".bin")
    files = []
    arguments = [ctx.attr.ptab, out.path]
    for target, name in ctx.attr.images.items():
        outputs = target.files.to_list()
        if len(outputs) != 1:
            fail("expected one binary for {}".format(name))
        file = outputs[0]
        files.append(file)
        arguments.append(name + "=" + file.path)
    ctx.actions.run(
        mnemonic = "SiFliFtab",
        executable = ctx.executable._gen,
        inputs = files,
        outputs = [out],
        arguments = arguments,
    )
    return [DefaultInfo(files = depset([out]))]

_ftab = rule(
    implementation = _ftab_impl,
    attrs = {
        "ptab": attr.string(mandatory = True),
        "images": attr.label_keyed_string_dict(mandatory = True, allow_files = True),
        "_gen": attr.label(default = "//components/ftab:generate", executable = True, cfg = "exec"),
    },
)

def sifli_ftab(name, plan, bootloader, app, extra_images = {}, **kwargs):
    """Build an FTAB, with optional DFU and extended binaries keyed by PTAB name."""
    images = {bootloader: "bootloader", app: "app"}
    for partition, binary in extra_images.items():
        if binary in images or partition in ("bootloader", "app"):
            fail("duplicate FTAB input: {}".format(partition))
        images[binary] = partition
    _ftab(
        name = name,
        ptab = json.encode(plan["ptab"]),
        images = images,
        **kwargs
    )
