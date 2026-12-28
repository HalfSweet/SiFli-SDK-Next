"""Validate and merge a SiliconSchema model into its distributable series.yaml."""

def _series_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + "/series.yaml")
    ctx.actions.run(
        mnemonic = "SiliconSchema",
        inputs = [ctx.file.chip] + ctx.files.common,
        outputs = [out],
        executable = ctx.executable._merge,
        arguments = [ctx.file.chip.path, out.path],
    )
    return [DefaultInfo(files = depset([out]))]

_series = rule(
    implementation = _series_impl,
    attrs = {
        "chip": attr.label(allow_single_file = [".yaml"], mandatory = True),
        "common": attr.label_list(allow_files = [".yaml", ".json"]),
        "_merge": attr.label(default = "//components/silicon_schema:merge", executable = True, cfg = "exec"),
    },
)

def silicon_series(name, series):
    """Validate and expand the package variants of one SiliconSchema model.

    Args:
        name: Model directory under upstream/chips.
        series: Hardware description shared by one or more models.
    """
    _series(
        name = name,
        chip = "upstream/chips/" + name + "/chip.yaml",
        common = native.glob([
            "upstream/common/schema/*.json",
            "upstream/common/*/" + series + "/*.yaml",
        ]) + native.glob(["errata/" + series + ".yaml"], allow_empty = True),
    )
