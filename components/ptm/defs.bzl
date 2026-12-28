"""Compile programs for the Parallel Task Machine of SF32LB57."""

load("@bazel_skylib//rules:run_binary.bzl", "run_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")

def ptm_library(name, srcs, **kwargs):
    """Compile .ptm sources and assemble .pasm sources into a C library.

    A source count.ptm gives the header count.ptm.h, which declares the program
    for sf_ptm_load(), and the listing count.ptm.lst. A source blink.pasm gives
    blink.pasm.h with the instruction words and the addresses of the labels, and
    blink.pasm.lst.

    Args:
        name: The C library to depend on.
        srcs: Files of this package ending in .ptm or .pasm.
        **kwargs: Common attributes of the library, such as visibility.
    """
    for src in srcs:
        if not src.endswith((".ptm", ".pasm")):
            fail("%s: a PTM source is named <stem>.ptm or <stem>.pasm" % src)
        outs = [src + suffix for suffix in (".c", ".h", ".lst")]
        run_binary(
            name = "%s_%s" % (name, src.replace("/", "_")),
            srcs = [src],
            outs = outs,
            args = ["$(execpath %s)" % file for file in [src] + outs],
            tool = Label("//components/ptm:compile"),
            visibility = ["//visibility:private"],
        )
    cc_library(
        name = name,
        srcs = [src + ".c" for src in srcs],
        hdrs = [src + ".h" for src in srcs],
        strip_include_prefix = ".",
        deps = [Label("//components/ptm")],
        **kwargs
    )
