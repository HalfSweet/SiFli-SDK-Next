"""Shared option declarations for product commands."""

from pathlib import Path

import click

from tools.bazel import COMPILATION_MODES
from tools.config import ConfigError
from tools.project import Product, discover_project, example_names


def product(name: str) -> Product:
    if name == ".":
        directory = discover_project(Path.cwd())
        if directory is None:
            raise click.UsageError(
                f"No product.yaml found from {Path.cwd()}. "
                "Run inside a project or specify an example name or project directory. "
                f"Available examples: {PRODUCTS}"
            )
        name = str(directory)
    try:
        return Product.locate(name)
    except ConfigError as exc:
        raise click.BadParameter(str(exc)) from exc


def resolve_product(selected: Product | None = None) -> Product:
    return selected or product(".")


MODE = {
    "names": ["--mode"],
    "type": click.Choice(["sram", "xip"]),
    "help": "Select the boot mode for this command. Defaults to XIP on supported NOR boards.",
}
PRESET = {
    "names": ["--preset"],
    "metavar": "NAME",
    "help": "Select configs/NAME.yaml in the product directory for this command.",
}
OPTIONAL_PRODUCT = {"names": ["product"], "type": product, "required": False}
PRODUCT = {**OPTIONAL_PRODUCT, "default": "."}
PRODUCTS_ARGUMENT = {**OPTIONAL_PRODUCT, "names": ["products"], "nargs": -1, "default": (".",)}
EXAMPLES = example_names()
PRODUCTS = ", ".join(EXAMPLES)
COMPILER = {
    "names": ["--toolchain"],
    "type": click.Choice(["gcc", "atfe"]),
    "envvar": "SIFLI_SDK_TOOLCHAIN",
    "default": "gcc",
    "help": "Firmware compiler. Defaults to the active SDK profile.",
}
TOOLCHAIN = {**COMPILER, "names": ["-t", "--toolchain"]}
BUILD_TYPE = {
    "names": ["--build-type"],
    "type": click.Choice(list(COMPILATION_MODES)),
    "default": "release",
    "show_default": True,
    "help": "Optimize for size with -Os or for stepping through code with -Og.",
}
AS_JSON = {"names": ["--json", "as_json"], "is_flag": True, "help": "Print JSON."}
