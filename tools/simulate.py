"""Run the Arm lab board from the load bytes in a product bundle."""

import subprocess
import tempfile
from pathlib import Path

from .config import ConfigError
from .project import built_product

# The AN505 CPU takes its initial stack pointer and entry from this address.
RESET_VECTORS = 0x10000000


def _guest(image, data: bytes, timeout: int) -> list[str]:
    base = image["code"]["origin"]
    command = [
        "qemu-system-arm",
        "-M",
        "mps2-an505",
        "-display",
        "none",
        "-serial",
        "none",
        "-monitor",
        "none",
        "-no-reboot",
        "-semihosting-config",
        "enable=on,target=native",
        "-device",
        f"loader,file=image.bin,addr={base:#x},force-raw=on",
    ]
    if base != RESET_VECTORS:
        command += ["-device", f"loader,file=vectors.bin,addr={RESET_VECTORS:#x},force-raw=on"]
    with tempfile.TemporaryDirectory() as directory:
        Path(directory, "image.bin").write_bytes(data)
        Path(directory, "vectors.bin").write_bytes(data[:8])
        result = subprocess.run(
            command, cwd=directory, capture_output=True, text=True, timeout=timeout, check=False
        )
    output = (result.stdout + result.stderr).splitlines()
    if result.returncode or not output or output[-1] != "PASS":
        raise ConfigError(f"QEMU failed ({result.returncode}): {output!r}")
    return output


def simulate(
    product: Path,
    folder: Path,
    *,
    echo=print,
    timeout=15,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    plan, payloads, _ = built_product(product, folder, preset=preset, target=target, mode=mode)
    if plan["soc"] != "mps2_an505":
        if plan["soc"] == "sf32lb57x":
            raise ConfigError("SF32LB57 requires --port DEVICE to run in RAM on a physical board")
        raise ConfigError("QEMU simulation is available only for the lab board")
    traces = {}
    for name, image in plan["images"].items():
        if echo:
            echo(f"{product.parent.name}/{name} · {image['processor']} · {image['runtime']}")
        traces[name] = _guest(image, payloads[name], timeout)
        if echo:
            echo("\n".join(traces[name]))
    return traces
