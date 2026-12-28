"""Select native configuration headers for every consumer in a firmware image."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")

NativeConfigInfo = provider(
    doc = "Marks the :config target of a component that supports per-image headers.",
    fields = {"label": "Canonical label that selects a header in firmware_image(configs = ...)."},
)

ImageConfigsInfo = provider(
    doc = "Header libraries selected for one image.",
    fields = {"libraries": "Canonical :config labels mapped to the selected CcInfo."},
)

def _image_configs_impl(ctx):
    return [ImageConfigsInfo(
        libraries = {key: target[CcInfo] for key, target in ctx.attr.libraries.items()},
    )]

image_configs = rule(
    implementation = _image_configs_impl,
    attrs = {"libraries": attr.string_keyed_label_dict(providers = [CcInfo])},
    doc = "Hold one image's component headers. firmware_images creates this target.",
)

def _component_config_impl(ctx):
    libraries = ctx.attr._configs[ImageConfigsInfo].libraries
    key = str(ctx.label)
    info = libraries[key] if key in libraries else ctx.attr.default_config[CcInfo]
    return [info, NativeConfigInfo(label = key)]

_component_config = rule(
    implementation = _component_config_impl,
    attrs = {
        "default_config": attr.label(mandatory = True, providers = [CcInfo]),
        "_configs": attr.label(default = "//bazel:configs", providers = [ImageConfigsInfo]),
    },
)

def native_config(header, deps = [], setting = False):
    """Publish a component's default header and let each image replace it.

    Args:
        header: Package-relative path to the default configuration header. Keep it out of
            any directory whose sources or public headers include it by its bare name.
            A quoted include searches that directory before the image's selection.
        deps: Header libraries required by the default configuration.
        setting: Use a dedicated label_setting registered in product.bzl. SDK ports
            need this when another component's configuration includes their headers.
    """
    # An application wrapper can include the qualified SDK path without
    # introducing a second candidate for the unqualified native header.
    cc_library(
        name = "defaults",
        hdrs = [header],
        deps = deps,
        visibility = ["//visibility:public"],
    )
    cc_library(
        name = "default_config",
        hdrs = [header],
        strip_include_prefix = header.rpartition("/")[0] or ".",
        deps = deps,
    )
    if setting:
        native.label_setting(
            name = "config",
            build_setting_default = ":default_config",
            visibility = ["//visibility:public"],
        )
    else:
        _component_config(
            name = "config",
            default_config = ":default_config",
            visibility = ["//visibility:public"],
        )
