"""Materialize the effective v3 table and the C view for each boot stage."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")

def _generate_impl(ctx):
    plan = ctx.actions.declare_file(ctx.label.name + ".json")
    ctx.actions.write(plan, ctx.attr.plan + "\n")
    outputs = [ctx.outputs.table] + ctx.outputs.headers
    ctx.actions.run(
        mnemonic = "SiFliPtab",
        executable = ctx.executable._generate,
        inputs = [plan],
        arguments = [plan.path] + [file.path for file in outputs],
        outputs = outputs,
    )

_generate = rule(
    implementation = _generate_impl,
    attrs = {
        "plan": attr.string(mandatory = True),
        "table": attr.output(mandatory = True),
        "headers": attr.output_list(mandatory = True),
        "_generate": attr.label(default = "//components/ptab:generate", executable = True, cfg = "exec"),
    },
)

def partition_table(name, plan, defines = {}):
    """Expose effective YAML and a separate C view for each partitioned image."""
    table = "generated/" + name + ".yaml"
    headers = []
    images = []
    for key, image in plan["images"].items():
        if "embedded_in" in image:
            continue
        suffix = "" if key == "app" else "_" + key
        directory = "generated" if not suffix else "generated/" + key
        header = directory + "/" + name + ".h"
        headers.append(header)
        images.append({"name": "main" if key == "app" else key, "core": image["core"]})
        native.filegroup(name = name + suffix + "_header", srcs = [header])
        cc_library(
            name = name + suffix + "_layout",
            hdrs = [header],
            includes = [directory],
        )
    _generate(
        name = name + "_generate",
        plan = json.encode({"ptab": plan["ptab"], "images": images, "defines": defines}),
        table = table,
        headers = headers,
    )
    native.filegroup(name = name, srcs = [table])
