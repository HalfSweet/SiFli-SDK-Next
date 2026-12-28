"""Build the same application and port in SRAM and NOR XIP products."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("//bazel:product.bzl", "component_deps", "firmware_image")
load("//components/coremark:bindings.bzl", "coremark_bindings")

def benchmark_image(plan, deps, main = "main.c"):
    """Bind the benchmark application to the selected image components."""
    cc_library(
        name = "benchmark",
        srcs = [main],
        deps = [Label("//components/clock"), Label("//components/runtime:api")] + component_deps(plan["images"]["app"]),
    )
    return firmware_image(
        bindings = {
            "coremark": coremark_bindings,
        },
        deps = [":benchmark"] + deps,
    )
