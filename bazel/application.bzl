"""Build an application using the boot mode selected by its resolved plan."""

load("//components/nor:defs.bzl", "nor_product")
load(":product.bzl", "firmware_product", _component_deps = "component_deps", _firmware_image = "firmware_image")

component_deps = _component_deps
firmware_image = _firmware_image

def firmware_application(plan, app, name = "firmware"):
    """Link the app with its selected layout and package the required boot images.

    Args:
        plan: Resolved configuration from configure_product.
        app: Application link root returned by firmware_image.
        name: Product label and output file prefix.
    """
    if plan["mode"] == "xip":
        nor_product(name = name, plan = plan, app = app)
    elif plan["mode"] == "sram":
        firmware_product(name = name, plan = plan, images = {"app": app})
    else:
        fail("Unsupported firmware mode: " + plan["mode"])
