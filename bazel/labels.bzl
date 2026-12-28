"""Resolve the target links recorded in a product plan."""

def plan_label(link, field = "target"):
    """Return the label of an SDK target or of one supplied beside the product.

    SDK targets resolve in this module and project targets in the calling
    package, including when the SDK is a Bzlmod dependency.

    Args:
        link: Plan entry holding an SDK-style label and an optional local flag.
        field: Key of the label in the entry.
    """
    if not link.get("local"):
        return Label(link[field])
    package = native.package_name()
    path = link[field] if not package else "//" + package + "/" + link[field][2:]
    return native.package_relative_label(path)
