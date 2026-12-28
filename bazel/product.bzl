"""One transition per image edge. Standard cc rules own every compile and link."""

load("@bazel_skylib//rules:expand_template.bzl", "expand_template")
load("@bazel_skylib//rules:write_file.bzl", "write_file")
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("//components/console:bindings.bzl", "console_bindings")
load("//components/fault:bindings.bzl", "fault_bindings")
load("//components/flash:bindings.bzl", "flash_partitions")
load("//components/memory:bindings.bzl", "dma_grants", "memory_bindings")
load("//components/mpu:bindings.bzl", "mpu_bindings")
load("//components/psram:bindings.bzl", "psram_bindings")
load(":constraints.bzl", "image_platform")
load(":labels.bzl", "plan_label")
load(":native_config.bzl", "NativeConfigInfo", "image_configs")

# These SDK ports have a dedicated setting so their headers can depend on one another.
# Other components share //bazel:configs and need no entry here.
_IMAGE_CONFIGS = {
    "freertos": "//components/freertos:config",
    "lvgl": "//components/lvgl:config",
    "rtx5": "//components/rtx5:config",
}

def _configure_image(settings, attr):
    result = {
        "//command_line_option:platforms": str(attr.platform),
        "//components/runtime:backend": attr.runtime,
        "//bazel:configs": attr.component_configs or str(Label("//bazel:no_configs")),
        "//bazel:features": attr.enabled_features,
        "//bazel:part": attr.part,
    }
    for key, flag in _IMAGE_CONFIGS.items():
        result[flag] = attr.configs.get(key, settings[flag])
    return result

_configure = transition(
    implementation = _configure_image,
    inputs = _IMAGE_CONFIGS.values(),
    outputs = [
        "//command_line_option:platforms",
        "//components/runtime:backend",
        "//bazel:configs",
        "//bazel:features",
        "//bazel:part",
    ] + _IMAGE_CONFIGS.values(),
)

def _image_impl(ctx):
    # An alias forwards the provider, but the component looks up its own label.
    for target, key in ctx.attr.config_targets.items():
        label = target[NativeConfigInfo].label
        if label != key:
            fail("Component configuration {} is an alias, use {}".format(key, label))
    elf = ctx.actions.declare_file(ctx.label.name + ".elf")
    ctx.actions.symlink(output = elf, target_file = ctx.file.binary)
    return [DefaultInfo(files = depset([elf]))]

_image = rule(
    implementation = _image_impl,
    attrs = {
        "binary": attr.label(allow_single_file = True, cfg = _configure),
        "platform": attr.label(mandatory = True),
        "runtime": attr.string(mandatory = True),
        "enabled_features": attr.string_list(),
        "part": attr.string(),
        "configs": attr.string_dict(),
        "component_configs": attr.string(),
        # Reject a misspelled label or a target that no component reads.
        "config_targets": attr.label_keyed_string_dict(
            cfg = _configure,
            providers = [NativeConfigInfo],
        ),
        "_allowlist_function_transition": attr.label(
            default = "@bazel_tools//tools/allowlists/function_transition_allowlist",
        ),
    },
)

def _product_impl(ctx):
    plan = ctx.actions.declare_file(ctx.label.name + ".plan.json")
    bundle = ctx.actions.declare_file(ctx.label.name + ".bin")
    manifest = ctx.actions.declare_file(ctx.label.name + ".manifest.json")
    ctx.actions.write(plan, ctx.attr.plan + "\n")
    args = ctx.actions.args()
    args.add_all([plan, bundle, manifest])
    for name, target in ctx.attr.images.items():
        args.add(name)
        args.add_all(target.files)
    ctx.actions.run(
        mnemonic = "FirmwarePack",
        executable = ctx.executable._pack,
        inputs = [plan] + ctx.files.images,
        outputs = [bundle, manifest],
        arguments = [args],
    )
    return [DefaultInfo(files = depset([plan, bundle, manifest] + ctx.files.images + ctx.files.binaries))]

_product = rule(
    implementation = _product_impl,
    attrs = {
        "plan": attr.string(mandatory = True),
        "images": attr.string_keyed_label_dict(mandatory = True),
        "binaries": attr.label_list(mandatory = True),
        "_pack": attr.label(default = "//tools:pack", executable = True, cfg = "exec"),
    },
)

def _config_key(key):
    """Return a built-in name or the canonical label of a component's :config target."""
    if key in _IMAGE_CONFIGS:
        return key
    if "/" not in key and ":" not in key:
        fail("Unknown component configuration " + key)
    label = str(native.package_relative_label(key))
    for name, flag in _IMAGE_CONFIGS.items():
        if label == str(Label(flag)):
            return name
    return label

def firmware_image(deps = [], bindings = {}, entry = None, platform_bindings = None, configs = {}):
    """Attach application code and generated data to the image's selected components.

    Args:
        deps: Additional direct Bazel dependencies such as the application library.
        bindings: Map each configured component to its typed C generator.
        entry: Custom bare-metal entry when no component supplies one.
        platform_bindings: Optional C definitions from the product and image plan.
        configs: Optional per-image header libraries. A key is freertos, lvgl, rtx5 or
            the label of another component's :config target.

    Returns:
        An image description for firmware_images.
    """
    selected = {}
    for key, value in configs.items():
        name = _config_key(key)
        if name in selected:
            fail("Duplicate component configuration " + key)
        selected[name] = str(native.package_relative_label(value))
    return struct(
        configs = {k: v for k, v in selected.items() if k in _IMAGE_CONFIGS},
        component_configs = {k: v for k, v in selected.items() if k not in _IMAGE_CONFIGS},
        deps = deps,
        bindings = {
            "console": console_bindings,
            "fault": fault_bindings,
            "memory": memory_bindings,
            "mpu": mpu_bindings,
            "psram": psram_bindings,
        } | bindings,
        entry = entry,
        platform_bindings = platform_bindings,
    )

def component_deps(image):
    """Return ordinary libraries for the application, excluding image entry and layout."""
    return [
        plan_label(link, "target")
        for link in image["components"].values()
        if "target" in link and "layout" not in link and "entry" not in link
    ]

def _linker_lists(names):
    # Each registry consists of word-aligned records from participating objects.
    return "\n".join([
        "        . = ALIGN(4); _{0}_list_start = .; KEEP(*(SORT_BY_NAME(._{0}.static.*))) _{0}_list_end = .;".format(name)
        for name in names
    ])

def _image_binary_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".bin")
    ctx.actions.run(
        mnemonic = "FirmwareBinary",
        executable = ctx.executable._pack,
        inputs = [ctx.file.elf],
        outputs = [out],
        arguments = ["--image", ctx.label.name, ctx.attr.layout, ctx.file.elf.path, out.path],
    )
    return [DefaultInfo(files = depset([out]))]

_image_binary = rule(
    implementation = _image_binary_impl,
    attrs = {
        "elf": attr.label(mandatory = True, allow_single_file = True),
        "layout": attr.string(mandatory = True),
        "_pack": attr.label(default = "//tools:pack", executable = True, cfg = "exec"),
    },
)

def firmware_images(name, plan, images):
    """Link each image independently under its target configuration.

    Args:
        name: The product target and output file prefix.
        plan: Validated product plan from configure_product.
        images: Dictionary mapping every image ID to a firmware_image.

    Returns:
        Configured ELF targets keyed by image ID and the corresponding load binaries.
    """
    for key in images:
        if key not in plan["images"]:
            fail("Unknown image root " + key)
    targets = {}
    for image_id, image in plan["images"].items():
        prefix = name + "_" + image_id
        root = images.get(image_id, firmware_image())
        links = image["components"].values()
        entries = [plan_label(link, "entry") for link in links if "entry" in link]
        layouts = [plan_label(link, "layout") for link in links if "layout" in link]
        if root.entry:
            entries.append(root.entry)
        if len(entries) != 1 or len(layouts) != 1:
            fail("{}: expected one entry and one layout, got {} and {}".format(image_id, entries, layouts))
        # Link application services before the entry adapter and startup library.
        deps = root.deps + component_deps(image)
        deps += [plan_label(link, "target") for link in links if "entry" in link and "layout" not in link]
        deps += [plan_label(link, "target") for link in links if "layout" in link]
        deps.append(Label("//components/clock:implementation"))

        data = dma_grants(image)
        if data:
            deps.append(Label("//components/memory:regions"))
        data = data + flash_partitions(plan, image)
        if root.platform_bindings:
            data = data + root.platform_bindings(plan, image)
        for kind in image["instances"]:
            if kind not in root.bindings:
                fail(("{0}: no C binding for active component {1}. Pass its generator, usually " +
                      "{1}_bindings from the component's bindings.bzl, in " +
                      "firmware_image(bindings = ...)").format(image_id, kind))
        for kind, emit in root.bindings.items():
            data = data + emit(image["instances"].get(kind, {}))
        image_platform(prefix + "_platform", plan, image)
        substitutions = {
            "@ROM_LISTS@": _linker_lists([item for link in links for item in link.get("rom_lists", [])]),
            "@RAM_LISTS@": _linker_lists([item for link in links for item in link.get("ram_lists", [])]),
            "@CODE_BASE@": str(image["code"]["origin"]),
            "@CODE_SIZE@": str(image["code"]["size"]),
        }
        if "ram" in image:
            substitutions["@RAM_BASE@"] = str(image["ram"]["origin"])
            substitutions["@RAM_SIZE@"] = str(image["ram"]["size"] - image["retained"]["size"])
            substitutions["@AUTO_HEAP@"] = "1" if image["auto_heap"] else "0"
            substitutions["@MAIN_STACK@"] = str(image["main_stack"])
            substitutions["@RETAINED_BASE@"] = str(image["retained"]["origin"])
            substitutions["@RETAINED_SIZE@"] = str(image["retained"]["size"])
        expand_template(
            name = prefix + "_layout",
            template = layouts[0],
            out = prefix + ".ld",
            substitutions = substitutions,
        )
        write_file(
            name = prefix + "_instances",
            out = prefix + ".c",
            content = [
                "#include <stdint.h>",
                "const uint32_t sf_clock_handoff_hz = {}U;".format(image["clock_hz"]),
            ] + data,
        )
        cc_binary(
            name = prefix + "_linked",
            srcs = [":" + prefix + "_instances"] + entries,
            deps = deps,
            additional_linker_inputs = [":" + prefix + "_layout"],
            linkopts = ["-Wl,-T,$(location :{}_layout)".format(prefix)],
            linkstatic = True,
            tags = ["manual"],
        )
        component_configs = ""
        if root.component_configs:
            image_configs(
                name = prefix + "_configs",
                libraries = root.component_configs,
                tags = ["manual"],
                visibility = ["//visibility:public"],
            )
            component_configs = str(native.package_relative_label(":" + prefix + "_configs"))
        _image(
            name = prefix,
            binary = ":" + prefix + "_linked",
            platform = ":" + prefix + "_platform",
            runtime = image["runtime"],
            enabled_features = image["features"],
            part = plan.get("part") or "",
            configs = root.configs,
            component_configs = component_configs,
            config_targets = {key: key for key in root.component_configs},
        )
        targets[image_id] = ":" + prefix
        _image_binary(
            name = image_id,
            elf = targets[image_id],
            layout = json.encode({k: image[k] for k in ["code", "ram", "retained", "core", "runtime", "processor", "abi", "slot", "embedded_in", "rom", "load", "xip", "forbidden_symbols"] if k in image}),
            visibility = ["//visibility:public"],
        )
    return struct(elfs = targets, binaries = [":" + key for key in sorted(targets)])

def firmware_product(name, plan, images):
    """Build a fixed-slot transport bundle for a simulator or RAM loader.

    Args:
        name: Product target and output file prefix.
        plan: Resolved product configuration.
        images: Image IDs mapped to firmware_image link roots.
    """
    targets = firmware_images(name, plan, images)
    _product(
        name = name,
        images = targets.elfs,
        binaries = targets.binaries,
        plan = json.encode(plan),
        visibility = ["//visibility:public"],
    )
