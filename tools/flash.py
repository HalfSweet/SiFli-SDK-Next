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
from components.secboot.format import load_root_key, sign_dfu_cmac, verify_dfu_cmac

from .bazel import bazel, output_dir
from .config import ROOT, ConfigError, Resolver
from .pack import digest, load_image
from .serial57 import VTOR, LinkError, connect
from .stub_client import STUB_SECTOR, StubClient, StubError
from .usb_dfu57 import (
    DEFAULT_PATCH_ADDR,
    resolve_usb_port,
    upload_dfu_ram_patch,
    wait_for_stub_port,
)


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


def build_usb_stub(
    *,
    stub: Path | None = None,
    root_key: Path | None = None,
    toolchain: str = "gcc",
) -> bytes:
    """Return a verified CMAC-signed SF32LB57x USB flash stub binary."""
    key = load_root_key(root_key)
    if stub is not None:
        signed = stub.read_bytes()
        verify_dfu_cmac(signed, key)
        return signed

    if root_key is None:
        bazel(
            "build",
            "//components/flash_stub/sf32lb57_usb:app_sign",
            "--compilation_mode=opt",
            cwd=ROOT,
            toolchain=toolchain,
        )
        signed = (
            output_dir(ROOT, build_type="release")
            / "components/flash_stub/sf32lb57_usb/app_sign.bin"
        ).read_bytes()
        verify_dfu_cmac(signed, key)
        return signed

    bazel(
        "build",
        "//components/flash_stub/sf32lb57_usb:firmware",
        "--compilation_mode=opt",
        cwd=ROOT,
        toolchain=toolchain,
    )
    raw = (
        output_dir(ROOT, build_type="release") / "components/flash_stub/sf32lb57_usb/app.bin"
    ).read_bytes()
    return sign_dfu_cmac(raw, key)


def _open_usb_stub(
    dfu_port: str,
    signed_stub: bytes,
    *,
    root_key: bytes,
    load_addr: int = DEFAULT_PATCH_ADDR,
) -> StubClient:
    """Connect to an already-running USB flash stub, or upload it via Boot ROM DFU first."""
    try:
        client = StubClient.open(dfu_port)
        try:
            client.hello(timeout=0.6, retries=2)
            return client
        except StubError:
            client.close()
    except StubError:
        pass

    print(f"Uploading signed SF32LB57x USB flash stub ({len(signed_stub)} bytes) to {dfu_port}...")
    upload_dfu_ram_patch(dfu_port, signed_stub, load_addr=load_addr, root_key=root_key)

    def _probe(candidate: str) -> bool:
        try:
            with StubClient.open(candidate) as probe_client:
                probe_client.hello(timeout=0.5, retries=2)
                return True
        except StubError:
            return False

    stub_port = wait_for_stub_port(preferred_port=dfu_port, probe_fn=_probe)
    client = StubClient.open(stub_port)
    client.hello(timeout=3.0, retries=6)
    return client


def _flash_usb(
    product,
    layout: dict,
    files: dict[int, bytes],
    selected: set[int],
    port: str | None,
    *,
    baseline: Path | None = None,
    backup: bool = False,
    stub: Path | None = None,
    root_key: Path | None = None,
    toolchain: str = "gcc",
) -> None:
    if layout["chip"] != "SF32LB57":
        raise ConfigError(
            f"USB download requires an SF32LB57 product, got {layout['chip']}"
        )
    base, erase = layout["base"], layout["erase_size"]
    if erase % STUB_SECTOR != 0:
        raise ConfigError(f"Unsupported NOR erase size {erase} for USB flash stub")

    size = max(addr + len(raw) for addr, raw in files.items()) - base
    size = (size + erase - 1) // erase * erase
    expected = None
    if baseline is not None:
        expected = baseline.read_bytes()
        if len(expected) < size or len(expected) % erase:
            raise ConfigError("baseline must cover every affected sector from the NOR base")
        size = len(expected)
    if size > layout["size"]:
        raise ConfigError("requested range exceeds the installed NOR")

    key = load_root_key(root_key)
    signed_stub = build_usb_stub(stub=stub, root_key=root_key, toolchain=toolchain)
    dfu_port = resolve_usb_port(port)

    with _open_usb_stub(dfu_port, signed_stub, root_key=key) as client:
        nor = client.probe(base)
        if nor.base != base or size > nor.size:
            raise ConfigError(
                f"Detected NOR at {nor.base:#x} ({nor.size} bytes) cannot hold "
                f"{size} bytes at {base:#x}"
            )
        print(
            f"Connected to USB flash stub (JEDEC {nor.jedec:#08x}, "
            f"{nor.size // (1024 * 1024)} MiB NOR at {nor.base:#010x})",
            flush=True,
        )

        if not backup and expected is None:
            selected_files = {addr: raw for addr, raw in files.items() if addr in selected}
            written_sectors = client.write_images(selected_files, verify=True)
            client.reset()
            print(
                f"Programmed and verified {len(selected_files)} image(s) over USB "
                f"({written_sectors} sector(s) updated)"
            )
            return

        before = client.read(base, size)
        if expected is not None and expected != before:
            raise ConfigError("flash differs from the supplied baseline, no sectors written")
        if expected is None and before[: len(files[base])] != files[base]:
            raise ConfigError(
                "different existing boot table, supply an inspected NOR dump with --baseline"
            )
        after, changed = sectors(before, base, erase, files)
        if not changed:
            client.reset()
            print("Flash already matches. No sectors written.")
            return

        stamp = datetime.now(UTC).strftime("%Y%m%d%H%M%Sutc")
        backup_dir = (
            product.workspace / "out" / layout["board"] / "backups" / ("before-flash-" + stamp)
        )
        backup_dir.mkdir(mode=0o700, parents=True)
        original = backup_dir / f"original-{base:#x}.bin"
        original.write_bytes(before)
        (backup_dir / "SHA256SUMS").write_text(
            f"{digest(before)}  {original.name}\n", encoding="utf-8"
        )
        if original.read_bytes() != before:
            raise ConfigError("failed to verify saved NOR backup")
        print(f"Backup verified  {backup_dir}", flush=True)

        for address in sorted(changed, reverse=True):
            offset = address - base
            (backup_dir / f"restore-{address:#x}.bin").write_bytes(before[offset : offset + erase])
            print(f"  {address:#010x}  {erase} bytes", flush=True)

        client.write_images(changed, verify=True)
        observed = client.read(base, size)
        if observed != after:
            first = next(i for i, (a, b) in enumerate(zip(observed, after, strict=True)) if a != b)
            raise ConfigError(
                f"NOR verification failed at {base + first:#x}, backup in {backup_dir}"
            )
        client.reset()
        report = {
            "board": layout["board"],
            "start": hex(base),
            "size": size,
            "tool": "sf32lb57_usb_flash_stub",
            "before_sha256": digest(before),
            "after_sha256": digest(observed),
            "changed_sectors": [hex(addr) for addr in sorted(changed)],
            "programmed_files_match": True,
            "other_bytes_in_range_match": True,
            "files": layout["files"],
        }
        (backup_dir / "readback.json").write_text(
            json.dumps(report, indent=2) + "\n", encoding="utf-8"
        )
        print(
            f"Verified {size} NOR bytes over USB, changed {len(changed)} sectors, "
            f"SHA-256 {digest(observed)}"
        )


def flash(
    product,
    folder,
    port,
    dry_run=False,
    baseline=None,
    *,
    backup=False,
    app_only=False,
    interface: str = "uart",
    stub: Path | None = None,
    root_key: Path | None = None,
    toolchain: str = "gcc",
    preset: str | None = None,
    target: str | None = None,
    mode: str | None = None,
):
    layout, files = checked_files(product.source, folder, preset=preset, target=target, mode=mode)
    if app_only and (backup or baseline is not None):
        raise ConfigError("--app-only cannot be combined with a backup or baseline")
    if interface not in ("uart", "usb"):
        raise ConfigError(f"Unsupported flash interface {interface!r}")
    if interface == "usb" and layout["chip"] != "SF32LB57":
        raise ConfigError(f"USB download requires an SF32LB57 product, got {layout['chip']}")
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
        if interface == "usb" and stub is not None:
            verify_dfu_cmac(stub.read_bytes(), load_root_key(root_key))
        return
    if interface == "usb":
        _flash_usb(
            product,
            layout,
            files,
            selected,
            port,
            baseline=baseline,
            backup=backup,
            stub=stub,
            root_key=root_key,
            toolchain=toolchain,
        )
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
