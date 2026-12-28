"""Assemble per-image binaries and a sparse NOR programming manifest."""

load("//bazel:product.bzl", "firmware_images")
load("//components/bootloader:defs.bzl", "bootloader_image")
load("//components/ftab:defs.bzl", "sifli_ftab")
load("//components/ptab:defs.bzl", "partition_table")

def _flash_set_impl(ctx):
    plan = ctx.actions.declare_file(ctx.label.name + ".plan.json")
    manifest = ctx.actions.declare_file("flash.json")
    ctx.actions.write(plan, ctx.attr.plan + "\n")
    outputs = [manifest]
    if "otadata" in json.decode(ctx.attr.plan)["ptab"]["bindings"]:
        outputs.append(ctx.actions.declare_file("otadata.bin"))
    inputs = [plan, ctx.file.ftab] + ctx.files.binaries
    ctx.actions.run(
        mnemonic = "FlashManifest",
        executable = ctx.executable._gen,
        inputs = inputs,
        outputs = outputs,
        arguments = [plan.path, manifest.path] + [file.path for file in inputs[1:]],
    )
    return [DefaultInfo(files = depset(outputs + [ctx.file.ptab] + inputs + ctx.files.elfs))]

_flash_set = rule(
    implementation = _flash_set_impl,
    attrs = {
        "ftab": attr.label(allow_single_file = True, mandatory = True),
        "ptab": attr.label(allow_single_file = True, mandatory = True),
        "binaries": attr.label_list(mandatory = True),
        "elfs": attr.label_list(mandatory = True),
        "plan": attr.string(mandatory = True),
        "_gen": attr.label(default = "//components/nor:manifest", executable = True, cfg = "exec"),
    },
)

def flash_product(name, plan, images, ptab, ftab):
    """Create per-image ELF and binary targets and a sparse programming set.

    Args:
        name: Name of the product.
        plan: Validated product plan.
        images: Image IDs mapped to firmware_image link roots.
        ptab: Partition YAML target.
        ftab: Flash table binary target.
    """
    targets = firmware_images(name, plan, images)
    _flash_set(
        name = name,
        ftab = ftab,
        ptab = ptab,
        plan = json.encode(plan),
        binaries = targets.binaries,
        elfs = targets.elfs.values(),
        visibility = ["//visibility:public"],
    )

def nor_product(plan, app, bootloader = None, name = "firmware"):
    """Build a factory NOR product with independent PTAB and FTAB targets.

    Args:
        plan: Validated product plan.
        app: Factory application image.
        bootloader: Optional firmware_image for a custom second-stage loader.
        name: Product label and output file prefix.
    """
    table = plan["ptab"]
    descriptor = table["partitions"][table["bindings"]["ftab"]]
    factory = plan["images"]["app"]
    loader = plan["images"]["bootloader"]
    update = {}
    if "ota" in table:
        update = {
            "SF_NOR_BASE": "0x%xu" % table["base"],
            "SF_APP_B_BASE": "0x%xu" % table["partitions"][table["ota"]["app"]]["address"],
            "SF_OTADATA_BASE": "0x%xu" % table["partitions"][table["ota"]["data"]]["address"],
        }
    partition_table(
        name = "ptab",
        plan = plan,
        defines = {
            "SF_TABLE_BASE": "0x%xu" % descriptor["address"],
            "SF_TABLE_CAPACITY": "0x%xu" % descriptor["size"],
            "SF_APP_BASE": "0x%xu" % factory["code"]["origin"],
            "SF_APP_CAPACITY": "0x%xu" % factory["code"]["size"],
            "SF_APP_STACK": "0x%xu" % factory["retained"]["origin"],
            "SF_BL_ADDRESS": '"0x%x"' % loader["code"]["origin"],
        } | update,
    )
    sifli_ftab(
        name = "ftab",
        app = ":app",
        bootloader = ":bootloader",
        plan = plan,
        visibility = ["//visibility:public"],
    )
    if bootloader == None:
        bootloader = bootloader_image(plan, layout = ":ptab_bootloader_layout")
    flash_product(
        name = name,
        ftab = ":ftab",
        images = {
            "app": app,
            "bootloader": bootloader,
        },
        plan = plan,
        ptab = ":ptab",
    )
