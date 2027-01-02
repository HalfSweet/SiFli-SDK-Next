"""Compile the public LL API on the same target platforms as the firmware."""

load("@bazel_skylib//rules:build_test.bzl", "build_test")
load("@rules_cc//cc:cc_library.bzl", "cc_library")

def _ll_platforms(_settings, _attr):
    return [
        {"//command_line_option:platforms": str(platform)}
        for platform in [
            Label("//examples/direct:firmware_app_platform"),
            Label("//examples/dual:firmware_hcpu_platform"),
            Label("//examples/dual:firmware_lcpu_platform"),
            Label("//examples/sf32lb58_core_coremark:firmware_app_platform"),
            Label("//tests:sf32lb58x_lcpu_platform"),
        ]
    ]

def _archives_impl(ctx):
    return [DefaultInfo(files = depset(transitive = [lib.files for lib in ctx.attr.library]))]

_archives = rule(
    implementation = _archives_impl,
    attrs = {
        "library": attr.label(cfg = transition(
            implementation = _ll_platforms,
            inputs = [],
            outputs = ["//command_line_option:platforms"],
        )),
        "_allowlist_function_transition": attr.label(
            default = "@bazel_tools//tools/allowlists/function_transition_allowlist",
        ),
    },
)

def ll_test(name):
    """Check all LL headers together without linking test code into the product.

    Args:
        name: Name of the Bazel build test.
    """
    cc_library(
        name = name + "_api",
        srcs = ["ll_headers.c"],
        copts = ["-Werror"],
        deps = ["//components/ll"],
        testonly = True,
        tags = ["manual"],
    )
    _archives(
        name = name + "_archives",
        library = ":" + name + "_api",
        testonly = True,
    )
    build_test(
        name = name,
        targets = [":" + name + "_archives"],
        size = "small",
    )
