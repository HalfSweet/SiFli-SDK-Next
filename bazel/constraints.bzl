"""Compose each firmware target platform from the selected components."""

load(":labels.bzl", "plan_label")

def image_platform(name, plan, image):
    """Instantiate the platform in the product package with SDK-owned labels."""
    constraints = [
        Label("//components/soc/" + plan["soc"]),
        Label("//components/soc:" + image["core"]),
        Label("//components/arch/arm:" + image["abi"]),
    ]
    if plan["board_constraint"]:
        constraints.append(plan_label(plan["board_constraint"]))
    if "ptab" in plan:
        constraints.append(Label("//components/nor:" + plan["ptab"]["storage"]))
    if image["xip"]:
        constraints.append(Label("//components/memory:xip"))
    native.platform(
        name = name,
        parents = [Label("//components/arch/arm:" + image["processor"] + "_base")],
        constraint_values = constraints,
    )
