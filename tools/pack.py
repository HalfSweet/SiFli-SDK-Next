"""Validate firmware ELF layouts and extract their loadable bytes."""

import hashlib
import io
import json
import struct
import sys
import zlib
from pathlib import Path

from elftools.common.exceptions import ELFError
from elftools.elf.constants import P_FLAGS
from elftools.elf.elffile import ELFFile

MACHINES = {"cortex_m33": "EM_ARM"}

# Reserved Cortex-M vectors 8 to 10. Keep in step with components/bootloader/image.h.
SEAL_OFFSET, SEAL_MAGIC = 32, 0x31494653


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def check_symbols(name: str, elf: ELFFile, forbidden: dict):
    """Section garbage collection keeps a driver descriptor only when linked code uses it."""
    if not forbidden:
        return
    table = elf.get_section_by_name(".symtab")
    if table is None:
        raise ValueError(f"{name}: peripheral ownership checks need the ELF symbol table")
    for symbol, reason in forbidden.items():
        if any(s["st_shndx"] != "SHN_UNDEF" for s in table.get_symbol_by_name(symbol) or []):
            raise ValueError(f"{name}: links {symbol}, but {reason}")


def _image_layout(image: dict) -> dict:
    return {
        "core": image["core"],
        "runtime": image["runtime"],
        "machine": MACHINES[image["processor"]],
        "load": image["code"]["origin"],
        "offset": image.get("slot", image["code"])["offset"],
        "capacity": image.get("slot", image["code"])["size"],
    }


def _inside(region, start, length):
    return region["origin"] <= start and start + length <= region["origin"] + region["size"]


def _reserve(spans, start, size, name):
    end = start + size
    for lo, hi, other in spans:
        if start < hi and lo < end:
            raise ValueError(f"{name} overlaps {other}")
    spans.append((start, end, name))


def seal(name: str, payload: bytes, capacity: int) -> bytes:
    """Add the length and CRC-32 that BL2 checks before starting an XIP image."""
    if any(payload[SEAL_OFFSET : SEAL_OFFSET + 12]):
        raise ValueError(f"{name}: reserved vectors 8 to 10 are in use")
    image = bytearray(payload)
    image.extend(b"\xff" * (-len(image) % 4))
    struct.pack_into("<II", image, SEAL_OFFSET, SEAL_MAGIC, len(image))
    struct.pack_into("<I", image, SEAL_OFFSET + 8, zlib.crc32(image))
    if len(image) > capacity:
        raise ValueError(f"{name}: the padded image exceeds the partition")
    return bytes(image)


def load_image(name: str, image: dict, raw: bytes) -> tuple[bytes, dict]:
    elf = ELFFile(io.BytesIO(raw))
    machine = MACHINES[image["processor"]]
    if elf.elfclass != 32 or not elf.little_endian or elf["e_type"] != "ET_EXEC":
        raise ValueError(f"{name}: expected little-endian ELF32 executable")
    if elf["e_machine"] != machine:
        raise ValueError(f"{name}: expected {machine}, got {elf['e_machine']}")
    # EF_ARM_ABI_FLOAT_HARD and EF_ARM_ABI_FLOAT_SOFT describe argument passing.
    abi_flags = elf["e_flags"] & 0x600
    if abi_flags != {"aapcs_vfp": 0x400, "aapcs_soft": 0x200}[image["abi"]]:
        raise ValueError(f"{name}: incompatible ABI flags {abi_flags:#x} for {image['abi']}")

    check_symbols(name, elf, image.get("forbidden_symbols", {}))

    code, ram = image["code"], image.get("ram")
    entry = elf["e_entry"]
    pc = entry & ~1
    load_spans, run_spans = [], []
    has_entry = False
    payload = bytearray()
    for index, seg in enumerate(elf.iter_segments("PT_LOAD")):
        where = f"{name}.LOAD[{index}]"
        va, pa = seg["p_vaddr"], seg["p_paddr"]
        stored, resident = seg["p_filesz"], seg["p_memsz"]
        if stored > resident or seg["p_offset"] + stored > len(raw):
            raise ValueError(f"{where}: invalid segment size")
        if not resident:
            continue
        _reserve(run_spans, va, resident, f"{where}.VMA")
        executable = seg["p_flags"] & P_FLAGS.PF_X
        writable = seg["p_flags"] & P_FLAGS.PF_W
        if writable and executable:
            raise ValueError(f"{where}: writable executable segment")
        region = ram if writable else code
        if not region or not _inside(region, va, resident):
            raise ValueError(f"{where}: runtime span outside {'RAM' if writable else 'code'}")
        if executable and va <= pc < va + stored:
            has_entry = True
        if not stored:
            continue  # BSS consumes RAM, never slot bytes.
        if not _inside(code, pa, stored) or (not writable and pa != va):
            raise ValueError(f"{where}: invalid load address {pa:#x}")
        _reserve(load_spans, pa, stored, f"{where}.LMA")
        start = pa - code["origin"]
        end = start + stored
        capacity = image.get("slot", code)["size"]
        if end > capacity:
            raise ValueError(f"{where}: load data exceeds partition by {end - capacity} bytes")
        if end > len(payload):
            payload.extend(b"\xff" * (end - len(payload)))
        payload[start:end] = seg.data()

    if not has_entry:
        raise ValueError(f"{name}: entry is outside executable bytes")
    if "embedded_in" in image:
        # The 57 ROM calls a Thumb hook instead of fetching an MSP/reset vector.
        if (
            image["rom"] != "bluetooth"
            or image["core"] != "lcpu"
            or image["load"] != 0x20410000
            or code["origin"] != 0x20410000
            or code["size"] != 0x3600
        ):
            raise ValueError(f"{name}: incompatible SF32LB57 Bluetooth ROM layout")
        magic, flags, hook = struct.unpack_from("<III", payload)
        if (
            (magic, flags, hook) != (0x48434150, 11, entry)
            or not entry & 1
            or pc != code["origin"] + 0x1000
        ):
            raise ValueError(f"{name}: invalid SF32LB57 ROM patch header")
        # Vendor patch data extends beyond its 2680-byte instruction image.
        if any(payload[0xA84:0x1000]):
            raise ValueError(f"{name}: vendor patch workspace must be zero")
    else:
        initial_sp, reset = struct.unpack_from("<II", payload)
        if reset != entry or not (reset & 1) or initial_sp != image["retained"]["origin"]:
            raise ValueError(f"{name}: invalid Cortex-M initial stack or reset vector")
        if image.get("xip"):
            payload = seal(name, payload, image.get("slot", code)["size"])

    return bytes(payload), {
        **_image_layout(image),
        "entry": entry,
        "used": len(payload),
        "sha256": digest(payload),
        "elf_sha256": digest(raw),
    }


def pack(plan: dict, files: dict[str, Path]) -> tuple[bytes, dict]:
    if plan["format"] != 1 or not files or files.keys() != plan["images"].keys():
        raise ValueError("expected format 1 and exactly one ELF per planned image")
    size = plan["bundle_size"]
    if not 0 < size <= 64 * 1024 * 1024:
        raise ValueError("invalid bundle capacity")
    bundle = bytearray(b"\xff" * size)
    entries = {}
    slots = []
    for name, image in sorted(plan["images"].items()):
        offset, capacity = image["slot"]["offset"], image["slot"]["size"]
        if offset < 0 or capacity <= 0 or offset + capacity > size:
            raise ValueError(f"{name}: partition outside bundle")
        _reserve(slots, offset, capacity, name)
        payload, entries[name] = load_image(name, image, files[name].read_bytes())
        bundle[offset : offset + len(payload)] = payload
    return bytes(bundle), {
        "format": 1,
        "board": plan["board"],
        "part": plan.get("part"),
        "soc": plan["soc"],
        "images": entries,
        "sha256": digest(bundle),
    }


def unpack(raw_plan: bytes, manifest: dict, bundle: bytes) -> tuple[dict, dict[str, bytes]]:
    """Check every partition against the plan before making any image available."""
    plan = json.loads(raw_plan)
    if (
        not isinstance(manifest, dict)
        or manifest.get("plan_sha256") != digest(raw_plan)
        or manifest.get("sha256") != digest(bundle)
        or len(bundle) != plan["bundle_size"]
    ):
        raise ValueError("product bundle or plan does not match the manifest")
    entries = manifest.get("images")
    if (
        any(manifest.get(key) != plan[key] for key in ("format", "board", "soc"))
        or manifest.get("part") != plan.get("part")
        or not isinstance(entries, dict)
        or entries.keys() != plan["images"].keys()
    ):
        raise ValueError("manifest does not describe the planned product")
    payloads = {}
    for name, image in plan["images"].items():
        info = entries[name]
        offset, capacity = image["slot"]["offset"], image["slot"]["size"]
        expected = _image_layout(image)
        if not isinstance(info, dict) or any(info.get(k) != v for k, v in expected.items()):
            raise ValueError(f"{name}: manifest differs from the image plan")
        used = info.get("used")
        if type(used) is not int or not 0 < used <= capacity:
            raise ValueError(f"{name}: invalid image length")
        payload = bundle[offset : offset + used]
        entry = int.from_bytes(payload[4:8], "little")
        if info.get("entry") != entry or digest(payload) != info.get("sha256"):
            raise ValueError(f"{name}: image does not match the manifest")
        payloads[name] = payload
    return plan, payloads


def main(plan_path: str, bundle_path: str, manifest_path: str, *args: str):
    raw_plan = Path(plan_path).read_bytes()
    files = dict(zip(args[::2], map(Path, args[1::2]), strict=True))
    if len(files) * 2 != len(args):
        raise ValueError("duplicate image ID")
    bundle, manifest = pack(json.loads(raw_plan), files)
    manifest["plan_sha256"] = digest(raw_plan)
    Path(bundle_path).write_bytes(bundle)
    Path(manifest_path).write_bytes(
        (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode()
    )


def binary(name: str, layout: str, elf: str, output: str):
    """Extract one validated load image without creating a padded bundle."""
    payload, _ = load_image(name, json.loads(layout), Path(elf).read_bytes())
    Path(output).write_bytes(payload)


def c_include(source: str, output: str):
    """Encode a validated image as initializer bytes for a C array."""
    data = Path(source).read_bytes()
    with Path(output).open("w", encoding="ascii", newline="\n") as stream:
        for start in range(0, len(data), 16):
            stream.write("".join(f"0x{byte:02x}," for byte in data[start : start + 16]) + "\n")


if __name__ == "__main__":
    try:
        if sys.argv[1] == "--c-include":
            c_include(*sys.argv[2:])
        elif sys.argv[1] == "--image":
            binary(*sys.argv[2:])
        else:
            main(*sys.argv[1:])
    except (ValueError, ELFError, OSError, struct.error) as exc:
        sys.exit(f"firmware pack: {exc}")
