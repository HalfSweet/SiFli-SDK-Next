"""Bazel products and their resolved component configuration."""

import json
import subprocess
import sys
from pathlib import Path

import click

from components.silicon_schema.model import SiliconSchema, models
from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.firmware import build_products, clean_product
from sdk_py_actions.options import (
    AS_JSON,
    BUILD_TYPE,
    EXAMPLES,
    MODE,
    OPTIONAL_PRODUCT,
    PRESET,
    PRODUCT,
    PRODUCTS,
    PRODUCTS_ARGUMENT,
    TOOLCHAIN,
    resolve_product,
)
from sdk_py_actions.options import product as parse_product
from tools import bazel as bazel_tools
from tools import compile_commands
from tools.config import ROOT, ConfigError, Resolver, board_names
from tools.menu import menu
from tools.project import Product, create_project, discover_project

EXTENSION_ID = "core"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None

TARGET = {
    "names": ["--target"],
    "metavar": "BOARD_OR_PART",
    "help": "Override the board or exact part number for this command only.",
}


def register(registry: CommandRegistry):
    registry.command(
        "init",
        init,
        help="Create a standalone Bazel application from an example or a part number.",
        arguments=[{"names": ["path"], "type": click.Path(path_type=Path)}],
        options=[
            {
                "names": ["--example"],
                "type": click.Choice(EXAMPLES),
                "help": "Example to copy. Defaults to freertos when --part is omitted.",
            },
            {
                "names": ["--part"],
                "help": "Create a minimal SRAM application for an exact part, e.g. SF32LB52JUD6.",
            },
        ],
    )
    registry.command(
        "set-target",
        set_target,
        help=(
            f"Save an SDK board ({', '.join(board_names())}), a project board from "
            "components/boards/ or an exact part such as SF32LB52JUD6 for the current "
            "project or a named product. Use --reset [PRODUCT] to restore "
            "the target from product.yaml."
        ),
        arguments=[{"names": ["target"], "required": False}, OPTIONAL_PRODUCT],
        options=[{"names": ["--reset"], "is_flag": True, "help": "Forget the saved target."}],
    )
    registry.command(
        "plan",
        plan,
        help="Validate a product and show its resolved plan.",
        arguments=[PRODUCT],
        options=[AS_JSON, PRESET, TARGET, MODE],
    )
    registry.command(
        "menu",
        configure,
        help="Inspect or edit active options.",
        arguments=[PRODUCT],
        options=[
            PRESET,
            MODE,
            {"names": ["--set", "changes"], "multiple": True, "metavar": "PATH=VALUE"},
            {"names": ["--edit"], "is_flag": True, "help": "Start a terminal editing session."},
            {
                "names": ["--save"],
                "is_flag": True,
                "help": "Save edits in the selected preset or, without a preset, product.yaml.",
            },
        ],
    )
    registry.command(
        "build",
        build,
        help=f"Build the current project, project directories or named examples ({PRODUCTS}).",
        arguments=[PRODUCTS_ARGUMENT],
        options=[TOOLCHAIN, BUILD_TYPE, PRESET, TARGET, MODE],
    )
    registry.command(
        "clean",
        clean_product,
        help="Remove the selected project's published firmware from build/ or -B PATH.",
        arguments=[PRODUCT],
    )
    registry.command(
        "fullclean",
        fullclean,
        help=(
            "Remove published firmware and clear the workspace's Bazel state. "
            "Without a project in the SDK, clear only the shared workspace state."
        ),
        arguments=[OPTIONAL_PRODUCT],
    )
    registry.group("cache", help="Inspect the Bazel caches.")
    registry.command(
        "cache/info",
        cache_info,
        help="Show workspace build state and global download cache locations and sizes.",
        arguments=[OPTIONAL_PRODUCT],
        options=[AS_JSON],
    )
    registry.command(
        "silicon",
        silicon,
        help="Validate SiliconSchema or inspect a packaged variant.",
        arguments=[{"names": ["model"], "required": False}],
        options=[{"names": ["--part"], "help": "Part number, e.g. SF32LB57GYD7N6."}, AS_JSON],
    )
    registry.command(
        "verify",
        verify,
        help="Run host checks, build products and test QEMU images.",
        options=[TOOLCHAIN],
    )


def init(sdk_ctx, path, example, part):
    create_project(path, example, part=part)


def set_target(sdk_ctx, target, product, reset):
    if reset:
        if product is not None:
            raise click.UsageError("Use set-target --reset [PRODUCT]")
        project = resolve_product(parse_product(target) if target is not None else None)
        project.target_file.unlink(missing_ok=True)
        click.echo(f"Using the target from {project.source}")
        return
    if target is None:
        raise click.UsageError("Specify a board or exact part number, or use --reset")
    project = resolve_product(product)
    selected = project.set_target(target)
    click.echo(f"Selected {selected} for {project.source.parent}")


def configure(sdk_ctx, product, changes, edit, save, preset, mode):
    if edit and save:
        raise click.UsageError("--edit and --save are mutually exclusive")
    menu(
        product.source,
        list(changes),
        edit,
        save,
        preset=preset,
        target=product.selected_target(),
        mode=mode,
    )


def build(sdk_ctx, products, toolchain, build_type, preset, target, mode):
    selections = {product: product.selected_target(target) for product in products}
    build_products(
        sdk_ctx, selections, toolchain=toolchain, preset=preset, mode=mode, build_type=build_type
    )


def _workspace_product(product: Product | None) -> Product | None:
    """Allow workspace-only operations inside the SDK, respecting module boundaries."""
    if product is not None:
        return product
    start = Path.cwd()
    project = discover_project(start)
    if project is not None:
        return parse_product(str(project))
    for directory in (start, *start.parents):
        if directory == ROOT:
            return None
        if (directory / "MODULE.bazel").is_file():
            break
    raise click.UsageError("Run inside a project or the SDK workspace, or specify a product.")


def fullclean(sdk_ctx, product):
    project = _workspace_product(product)
    if project is None and sdk_ctx.config.build_dir_explicit:
        raise click.UsageError("Using -B with fullclean requires a project.")
    if project is not None:
        clean_product(sdk_ctx, project)
    workspace = project.workspace if project is not None else ROOT
    if workspace == ROOT:
        click.echo("All SDK examples share this Bazel workspace.")
    click.echo(f"Clearing local Bazel state in {workspace}. Global downloads are preserved.")
    bazel_tools.clean_cache(workspace)
    compile_commands.remove(workspace)


def _size(size: int) -> str:
    if size < 1024:
        return f"{size} B"
    value = size / 1024
    for unit in ("KiB", "MiB", "GiB"):
        if value < 1024:
            return f"{value:.1f} {unit}"
        value /= 1024
    return f"{value:.1f} TiB"


def cache_info(sdk_ctx, product, as_json):
    if sdk_ctx.config.build_dir_explicit:
        raise click.UsageError(
            "-B selects a firmware directory and cannot be used with cache info."
        )
    project = _workspace_product(product)
    info = bazel_tools.cache_info(project.workspace if project is not None else ROOT)
    if as_json:
        click.echo(json.dumps(info, indent=2, sort_keys=True, ensure_ascii=False))
        return
    click.echo(f"Workspace {info['workspace']}")
    for key, label in (
        ("output_base", "Local Bazel output base"),
        ("repository_cache", "Global repository cache"),
    ):
        entry = info[key]
        click.echo(f"{label}  {_size(entry['bytes'])}  {entry['path']}")


def verify(sdk_ctx, toolchain: str):
    """Always safe to run without a connected board."""
    subprocess.run(
        [sys.executable, "-m", "unittest", "discover", "-s", "tests"], cwd=ROOT, check=True
    )
    bazel_tools.bazel("test", "//tests:all", "--test_output=errors", toolchain=toolchain)
    # Bazel leaves the bundles out of the output tree when the tests above come from a
    # cache, so this step builds them. Never contact the lab in verify.
    subprocess.run(
        [
            sys.executable,
            str(ROOT / "sdk.py"),
            "test",
            "run",
            "--platform",
            "lab",
            "--backend",
            "qemu",
            "--tag",
            "qemu",
            "--toolchain",
            toolchain,
        ],
        cwd=ROOT,
        check=True,
    )


def silicon(sdk_ctx, model, part, as_json):
    if (part or as_json) and not model:
        raise ConfigError("specify the model to inspect a variant or export JSON")
    for name in [model] if model else models():
        db = SiliconSchema(name)
        if part:
            variant = db.variant(part)
            if as_json:
                print(json.dumps(variant, indent=2, ensure_ascii=False))
            else:
                print(variant["part_number"], variant["package"], variant.get("description", ""))
                for device in variant.get("memory", []):
                    print(f"  {device['mpi']}  {device['type']}  {device['size']} bytes")
        elif as_json:
            print(json.dumps(db.chip, indent=2, ensure_ascii=False))
        else:
            print(
                f"{name}  {db.chip['lifecycle']}  {len(db.variants)} parts  {len(db.routes)} muxable pads"
            )


def plan(sdk_ctx, product, as_json, preset, target, mode):
    selected = product.selected_target(target)
    plan = Resolver().resolve(product.source, preset=preset, target=selected, mode=mode).plan
    if as_json:
        print(json.dumps(plan, indent=2, sort_keys=True, ensure_ascii=False))
        return
    print(f"Boot mode {plan['mode'].upper()}")
    if "preset" in plan:
        print(f"Preset {plan['preset']}")
    if "ptab" in plan:
        t = plan["ptab"]
        print(f"{plan['board']} · {t['chip']} · ptab v{t['version']} · {t['storage']}")
        print("  " + " + ".join([t["source"], *t["overlays"]]))
        for item in sorted(t["partitions"].values(), key=lambda p: p["address"]):
            print(f"  {item['name']:<24} {item['address']:#010x}  {item['size']:#x}")
    else:
        print(f"{plan['board'] or plan['part']} · {plan['soc']} · {plan['bundle_size']} bytes")
    for name, image in plan["images"].items():
        print(
            f"  {name}  {image['core']}  {image['processor']}  {image['abi']}  {image['runtime']}"
        )
        if "lifetime" in image:
            print(f"    SRAM lifetime  {image['lifetime']}")
        for kind, link in image["components"].items():
            print(f"    {kind}  {link.get('target', '(bindings)')}")
        if "embedded_in" in image:
            print(f"    ROM extension embedded in {image['embedded_in']}")
        for key in ("code", "ram", "slot"):
            if key not in image:
                continue
            field = image[key]
            start = field.get("origin", field["offset"])
            print(f"    {key:<5} [{start:#x}, {start + field['size']:#x})")
    for resource, owner in plan["owners"].items():
        print(f"  {resource}  {owner}")
