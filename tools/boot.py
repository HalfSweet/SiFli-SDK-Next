"""Expand an application's images into either a board NOR product or an SRAM bundle."""

from pathlib import Path

from .resources import ConfigError


def _sram_layout(images: dict, board: dict, directory: Path, inputs: set[Path], load) -> dict:
    """A project can replace the complete layout for a custom SRAM loader."""
    path = directory / "sram.yaml"
    if path.is_symlink():
        raise ConfigError(f"{path}: expected a project-local SRAM layout")
    inputs.add(path.resolve())
    if path.is_file():
        layout = load(path, "sram_layout")
        if layout["images"].keys() != images.keys():
            raise ConfigError(f"{path}: expected layouts for exactly {sorted(images)}")
        return layout

    offset = 0
    slots = {}
    for name, image in sorted(images.items()):
        core = image["core"]
        memory = board["cores"][core].get("sram")
        if not memory:
            raise ConfigError(f"{name}: {core} has no default SRAM layout, provide sram.yaml")
        size = memory["code"]["size"]
        slots[name] = {**memory, "slot": {"offset": offset, "size": size}}
        offset += size
    return {"bundle_size": offset, "images": slots}


def boot_product(product: dict, board: dict, mode: str | None, directory: Path, inputs, load):
    """Choose the mode after target resolution. Never modify the application's source data."""
    images = product["images"]
    if "bootloader" in images:
        raise ConfigError("bootloader is a reserved image supplied by the XIP boot profile")
    for name, image in images.items():
        if image["core"] not in board["cores"]:
            raise ConfigError(
                f"{name}: unknown core {image['core']} on {board.get('part') or board['soc']}"
            )

    roots = {name for name, image in images.items() if "embedded_in" not in image}
    has_nor = "nor" in board
    factory_app = roots == {"app"} and images["app"]["core"] == "hcpu"
    if mode is None:
        mode = "xip" if has_nor and factory_app else "sram"
    if mode == "sram":
        if len(roots) != len(images):
            raise ConfigError("embedded ROM extensions require XIP mode")
        layout = _sram_layout(images, board, directory, inputs, load)
        return {
            "mode": mode,
            "bundle_size": layout["bundle_size"],
            "images": {name: {**image, **layout["images"][name]} for name, image in images.items()},
        }
    if mode != "xip":
        raise ConfigError(f"unknown boot mode {mode!r}, choose sram or xip")
    if not has_nor:
        raise ConfigError("XIP requires a board with bootable NOR geometry, use --mode sram")
    if not factory_app:
        raise ConfigError("XIP requires one HCPU app, use --mode sram for standalone images")
    if any(image.get("embedded_in", "app") != "app" for image in images.values()):
        raise ConfigError("a ROM extension must be embedded in the application")
    return {
        "mode": mode,
        "images": {
            **images,
            "bootloader": {
                "core": "hcpu",
                "runtime": "baremetal",
                "components": {"startup": {}, "bootloader": {}},
            },
        },
    }
