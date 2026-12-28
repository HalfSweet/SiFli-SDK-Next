"""Assemble the portable blink application with typed pulse bindings."""

load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("//bazel:application.bzl", "firmware_application", "firmware_image")
load("//components/pulse:bindings.bzl", "pulse_bindings")

def blink_image(app = None, main = None, deps = []):
    """Attach the pulse array to a library or compile an editable main source."""
    if main:
        if app:
            fail("Choose either an application library or a main source")
        cc_library(
            name = "application",
            srcs = [main],
            deps = [Label("//components/pulse"), Label("//components/runtime:api")],
        )
        app = ":application"
    return firmware_image(
        deps = [app or Label("//components/blink")] + deps,
        bindings = {"pulse": pulse_bindings},
    )

def blink_product(name, plan, deps, main = None):
    """Build the portable blink application with the selected boot layout."""
    app = blink_image(main = main, deps = deps)
    firmware_application(name = name, plan = plan, app = app)
