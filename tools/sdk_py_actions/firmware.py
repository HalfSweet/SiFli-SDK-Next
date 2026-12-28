"""Build selected products and publish or clean only their firmware deliverables."""

import subprocess
from functools import partial
from pathlib import Path

import click

from sdk_py_actions.cli import SdkContext
from tools import compile_commands
from tools.artifacts import build_directory, clean_artifacts, publish_artifacts
from tools.bazel import bazel, output_dir, product_flags
from tools.config import ConfigError
from tools.project import BUILD_DIR, Product


def _destinations(sdk_ctx: SdkContext, products) -> dict[Product, Path]:
    override = Path(sdk_ctx.build_dir) if sdk_ctx.config.build_dir_explicit else None
    destinations = {}
    for product in products:
        project = product.source.parent
        destination = project / BUILD_DIR
        if override is not None:
            destination = override / project.name if len(products) > 1 else override
        try:
            resolved = build_directory(destination)
        except ConfigError as exc:
            raise click.UsageError(str(exc)) from exc
        if resolved in (project, product.workspace) or (resolved / "product.yaml").is_file():
            raise click.UsageError("The build directory must differ from the project directory")
        if any(
            resolved.is_relative_to((product.workspace / tree).resolve())
            for tree in (
                "bazel-bin",
                "bazel-out",
                "bazel-testlogs",
                f"bazel-{product.workspace.name}",
            )
        ):
            raise click.UsageError(f"{destination}: choose a directory outside Bazel outputs")
        if resolved in destinations.values():
            raise click.UsageError(
                f"Multiple projects would write to {resolved}. Use separate -B paths."
            )
        destinations[product] = resolved
    return destinations


def firmware_directory(sdk_ctx: SdkContext, product: Product) -> Path:
    """Locate the published firmware of a product without building it."""
    return _destinations(sdk_ctx, [product])[product]


def clean_product(sdk_ctx: SdkContext, product: Product) -> None:
    destination = firmware_directory(sdk_ctx, product)
    removed = clean_artifacts(destination)
    if removed:
        noun = "file" if removed == 1 else "files"
        click.echo(f"Removed {removed} firmware {noun} from {destination}")
    else:
        click.echo(f"No published firmware in {destination}")


def build_products(
    sdk_ctx: SdkContext,
    selections: dict[Product, str | None],
    *,
    toolchain: str,
    preset: str | None,
    mode: str | None,
    build_type: str,
) -> dict[Product, Path]:
    """Resolve all destinations before starting a build, including multi-project invocations."""
    destinations = _destinations(sdk_ctx, selections)
    groups, databases = {}, {}
    for product, target in selections.items():
        groups.setdefault((product.workspace, target), []).append(product)

    for (workspace, target), products in groups.items():
        labels = [product.target for product in products]
        variant = {"target": target, "mode": mode, "build_type": build_type}
        flags = product_flags(products, preset, **variant)
        database = databases.setdefault(workspace, {})
        refresh = partial(compile_commands.update, workspace, labels, flags, toolchain, database)
        try:
            bazel("build", *labels, *flags, cwd=workspace, toolchain=toolchain)
        except subprocess.CalledProcessError:
            # Editors help most while the code does not compile.
            refresh(quiet=True)
            raise
        refresh()
        source = output_dir(workspace, preset=preset, **variant)
        for product in products:
            destination = destinations[product]
            publish_artifacts(source / product.package, destination)
            click.echo(f"Firmware written to {destination}")
    return destinations
