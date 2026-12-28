"""Program and verify build artifacts with sftool. Backups and full comparisons are opt-in."""

import json
import shutil
import struct
import subprocess
import tempfile
import time
from datetime import UTC, datetime
from pathlib import Path

from elftools.common.exceptions import ELFError

from components.ftab.generate import generate_ftab_binary
from components.nor.layout import CONTROLLERS
from components.nor.manifest import blank_records, describe

from .config import ConfigError, Resolver
from .pack import digest, load_image
from .serial57 import VTOR, LinkError, connect


def flashable(plan) -> bool:
    """Programming depends on the SoC and its boot table, never on the board name."""
    return (
        "ptab" in plan
        and plan["soc"] in ("sf32lb52x", "sf32lb57x")
        and plan["ptab"]["storage"] in CONTROLLERS
    )


def checked_files(
    product: Path,
    folder: Path,
    *,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    """Check all artifacts against the current product before opening any device."""
    plan = Resolver().resolve(product, preset=preset, target=target, mode=mode).plan
    if not flashable(plan):
        raise ConfigError(
            f"flash requires an SF32LB52 or SF32LB57 product booting from NOR, "
            f"got {plan['soc']} in {plan['mode']} mode"
        )
    if json.loads((folder / "firmware.plan.json").read_bytes()) != plan:
        raise ConfigError("Bazel and CLI plans differ")
    files = {}
    try:
        for name, image in plan["images"].items():
            expected_clock = 24_000_000 if image["core"] == "lcpu" else 48_000_000
            if image["processor"] != "cortex_m33" or image["clock_hz"] != expected_clock:
                raise ValueError(f"{name}: unexpected processor or clock")
            elf = (folder / f"firmware_{name}.elf").read_bytes()
            files[name], _ = load_image(name, image, elf)
        roots = {
            name: files[name] for name, img in plan["images"].items() if "embedded_in" not in img
        }
        files["ftab"] = generate_ftab_binary(plan["ptab"], roots)
        files.update(blank_records(plan))
        layout = describe(plan, files)
    except (ValueError, ELFError, struct.error) as exc:
        raise ConfigError(f"invalid flash product: {exc}") from exc
    if json.loads((folder / "flash.json").read_bytes()) != layout:
        raise ConfigError("flash.json differs from the validated binaries")
    for name, data in files.items():
        if data != (folder / (name + ".bin")).read_bytes():
            raise ConfigError(f"{name}.bin differs from the validated product")
    return layout, {entry["address"]: files[Path(n).stem] for n, entry in layout["files"].items()}


def sectors(before, base, erase, files):
    """Preserve every unowned byte, including partial last sectors."""
    if not before or len(before) % erase:
        raise ConfigError("unaligned flash readback")
    after = bytearray(before)
    end = 0
    for address, data in sorted(files.items()):
        offset = address - base
        if offset < end or not data or offset + len(data) > len(before):
            raise ConfigError(f"overlapping or out-of-range write at {address:#x}")
        end = offset + len(data)
        after[offset:end] = data
    changed = {}
    for offset in range(0, len(before), erase):
        previous, desired = before[offset : offset + erase], after[offset : offset + erase]
        if previous != desired:
            changed[base + offset] = bytes(desired)
    return bytes(after), changed


def _tool():
    executable = shutil.which("sftool")
    if executable is None:
        raise ConfigError("Activate the default SDK profile or add sftool to PATH")
    return executable


def check_target(port: str, series: str, base: int | None, app_address: int | None = None):
    """Confirm the silicon, and for an app-only update the installed layout, before writing NOR."""
    # The installed firmware may use its console at another rate. The boot vector of the
    # application is out of reach then, because the link works only during the boot ROM.
    for attempt in range(3):
        try:
            with connect(port, reset=app_address is None) as link:
                vector = link.identify(series=series, any_package=True, nor=base)
                # The boot ROM of SF32LB52 waits about 2 s before it starts BL2.
                deadline = time.monotonic() + 5
                while app_address not in (None, vector) and time.monotonic() < deadline:
                    time.sleep(0.05)
                    vector = link.read(VTOR)
            break
        except LinkError:  # The firmware can print into an answer on the shared UART.
            if attempt == 2:
                raise
    if app_address is not None and vector != app_address:
        raise ConfigError("unexpected current boot vector, program the full image set first")


def flash(
    product,
    folder,
    port,
    dry_run=False,
    baseline=None,
    *,
    backup=False,
    app_only=False,
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    layout, files = checked_files(product.source, folder, preset=preset, target=target, mode=mode)
    if app_only and (backup or baseline is not None):
        raise ConfigError("--app-only cannot be combined with a backup or baseline")
    # Stale update records could keep starting the other slot.
    selected = {
        entry["address"]
        for name, entry in layout["files"].items()
        if not app_only or name in ("app.bin", "otadata.bin")
    }
    base, erase = layout["base"], layout["erase_size"]
    for name, entry in sorted(layout["files"].items(), key=lambda p: p[1]["address"]):
        if entry["address"] not in selected:
            continue
        print(
            f"{entry['address']:#010x}  {name:<18} {entry['length']:>6} bytes  {entry['sha256']}",
            flush=True,
        )
    for name, info in layout.get("embedded", {}).items():
        print(
            f"  {name} embedded in {info['container']} at +{info['offset']:#x}, {info['length']} bytes"
        )
    if dry_run:
        return
    if not port:
        raise ConfigError("select the board's USB-UART with --port DEVICE or use --dry-run")
    size = max(addr + len(raw) for addr, raw in files.items()) - base
    size = (size + erase - 1) // erase * erase
    expected = None
    if baseline:
        expected = baseline.read_bytes()
        if len(expected) < size or len(expected) % erase:
            raise ConfigError("baseline must cover every affected sector from the NOR base")
        size = len(expected)
    if size > layout["size"]:
        raise ConfigError("requested range exceeds the installed NOR")
    tool = _tool()
    cmd = [
        tool,
        "-c",
        layout["chip"],
        "-m",
        "nor",
        "-p",
        port,
        "-b",
        "1000000",
        "--connect-attempts",
        "2",
        "-q",
    ]

    def read(path):
        subprocess.run(
            [*cmd, "read_flash", f"{path}@{base:#x}:{size:#x}"],
            check=True,
            timeout=60 + size // 20000,
        )
        data = path.read_bytes()
        if len(data) != size:
            raise ConfigError(f"short NOR read: {len(data)} of {size}")
        return data

    app = layout["files"]["app.bin"]["address"]
    check_target(port, layout["chip"], base, app if app_only else None)

    with tempfile.TemporaryDirectory() as temp:
        if not backup and expected is None:
            # Only erase sectors belonging to the selected ptab partitions.
            # Stage the exact in-memory payloads that passed ELF/manifest checks.
            writes = []
            for address, raw in sorted(files.items(), reverse=True):
                if address not in selected:
                    continue
                source = Path(temp) / f"write-{address:#x}.bin"
                source.write_bytes(raw)
                writes.append(f"{source}@{address:#x}")
            subprocess.run(
                [*cmd, "write_flash", "--verify", *writes], check=True, timeout=60 + size // 10000
            )
            print(f"Programmed and verified {len(writes)} image(s) with sftool")
            return
        version = subprocess.check_output([tool, "--version"], text=True, timeout=10).strip()
        before = read(Path(temp) / "before.bin")
        if expected is not None and expected != before:
            raise ConfigError("flash differs from the supplied baseline, no sectors written")
        if expected is None and before[: len(files[base])] != files[base]:
            raise ConfigError(
                "different existing boot table, supply an inspected NOR dump with --baseline"
            )
        after, changed = sectors(before, base, erase, files)
        if not changed:
            print("Flash already matches. No sectors written.")
            return
        stamp = datetime.now(UTC).strftime("%Y%m%d%H%M%Sutc")
        backup = product.workspace / "out" / layout["board"] / "backups" / ("before-flash-" + stamp)
        backup.mkdir(mode=0o700, parents=True)
        original = backup / f"original-{base:#x}.bin"
        original.write_bytes(before)
        (backup / "SHA256SUMS").write_text(f"{digest(before)}  {original.name}\n", encoding="utf-8")
        if original.read_bytes() != before:
            raise ConfigError("failed to verify saved NOR backup")
        print(f"Backup verified  {backup}", flush=True)
        # App, then BL2, then ftab. Within the table publish the magic sector last.
        writes = []
        for address in sorted(changed, reverse=True):
            offset = address - base
            (backup / f"restore-{address:#x}.bin").write_bytes(before[offset : offset + erase])
            source = Path(temp) / f"write-{address:#x}.bin"
            source.write_bytes(changed[address])
            writes.append(f"{source}@{address:#x}")
            print(f"  {address:#010x}  {erase} bytes", flush=True)
        subprocess.run(
            [*cmd, "write_flash", "--verify", *writes], check=True, timeout=60 + size // 10000
        )
        observed = read(Path(temp) / "after.bin")
        if observed != after:
            first = next(i for i, (a, b) in enumerate(zip(observed, after, strict=True)) if a != b)
            raise ConfigError(f"NOR verification failed at {base + first:#x}, backup in {backup}")
        report = {
            "board": layout["board"],
            "start": hex(base),
            "size": size,
            "tool": version,
            "before_sha256": digest(before),
            "after_sha256": digest(observed),
            "changed_sectors": [hex(addr) for addr in sorted(changed)],
            "programmed_files_match": True,
            "other_bytes_in_range_match": True,
            "files": layout["files"],
        }
        (backup / "readback.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(
            f"Verified {size} NOR bytes, changed {len(changed)} sectors, SHA-256 {digest(observed)}"
        )
