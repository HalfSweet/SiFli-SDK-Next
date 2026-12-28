"""Bridge the test runner to SDK Next products and the Lab Agent wire format."""

import json
import subprocess
import tempfile
from pathlib import Path

from tools.bazel import BAZEL_BIN, bazel, output_dir
from tools.config import ConfigError, Resolver
from tools.flash import checked_files, flashable
from tools.project import Product

from .errors import BuildError, DiscoveryError, FirmwareError
from .firmware import build_package


def product_plan(instance, project_dir: str) -> dict:
    if instance.extra_args or instance.extra_configs:
        raise DiscoveryError(f"{instance.id}: put build settings in the product and its presets")
    try:
        product = Product.locate(project_dir)
        return Resolver().resolve(product.source).plan
    except (ConfigError, OSError) as exc:
        raise DiscoveryError(f"{instance.id}: {exc}") from exc


def plan(instance, project_dir: str, platform: str) -> str:
    resolved = product_plan(instance, project_dir)
    product = Product.locate(project_dir)
    target = resolved["board"] or resolved["part"]
    if target != platform:
        raise DiscoveryError(
            f"{instance.id}: {product.source} targets {target}, requested {platform}"
        )
    if not instance.build_only and not instance.skip:
        if platform == "lab":
            if instance.harness != "console" or instance.fixtures or instance.consoles:
                raise DiscoveryError(f"{instance.id}: lab provides a read-only QEMU console")
        elif not flashable(resolved):
            raise DiscoveryError(f"{instance.id}: hardware runs require an SF32LB57 NOR product")
    return str(product.workspace / BAZEL_BIN / product.package)


def build(project_dir: str, jobs: int, *, toolchain: str) -> tuple[str, str]:
    product = Product.locate(project_dir)
    try:
        log = bazel(
            "build",
            product.target,
            f"--jobs={jobs}",
            cwd=product.workspace,
            toolchain=toolchain,
            log=True,
        )
        return log, str(output_dir(product.workspace) / product.package)
    except subprocess.CalledProcessError as exc:
        raise BuildError(f"Bazel failed for {product.target}", output=exc.stdout or "") from exc


def package_product(project_dir: str, build_dir: str, metadata: dict) -> bytes:
    """Translate only the verified in-memory NOR payloads into the agent protocol."""
    try:
        layout, contents = checked_files(Path(project_dir) / "product.yaml", Path(build_dir))
    except (ConfigError, ValueError, OSError) as exc:
        raise FirmwareError(f"Invalid product output: {exc}") from exc
    if layout["board"] != metadata["platform"]:
        raise FirmwareError("Firmware platform differs from the requested testbed")
    # Program the boot table last, exactly as in sdk.py flash. An embedded LCPU
    # payload travels inside its parent image and never gets a second write.
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        files = []
        loads = []
        for name, entry in sorted(
            layout["files"].items(), key=lambda pair: pair[1]["address"], reverse=True
        ):
            address = entry["address"]
            (root / name).write_bytes(contents[address])
            files.append({"path": name, "address": hex(address)})
            loads.append(f"loadbin {name} {address:#x}")
        manifest = {
            "chip": layout["chip"],
            "memory": "nor",
            "base": hex(layout["base"]),
            "write_flash": {"files": files, "verify": True},
        }
        (root / "sftool_param.json").write_text(json.dumps(manifest), encoding="utf-8")
        (root / "download.jlink").write_text("\n".join(loads) + "\n", encoding="ascii")
        return build_package(directory, metadata)
