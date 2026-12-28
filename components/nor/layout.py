"""Bind the NOR boot profile to physical resources after generic PTAB resolution."""

from components.ftab.format import TABLE_SIZE, Slot
from components.ftab.generate import partition_slots
from components.ptab.address import canonical_region, memory_region, parse_size
from tools.resources import ConfigError

# Constraint values of the same names in BUILD.bazel select the driver code.
CONTROLLERS = ("mpi2", "mpi3")


def _span(area, memory, size):
    source = canonical_region(area["region"])
    if source not in memory:
        raise ConfigError(f"ptab: {source} is not installed on the board")
    return {"region": memory[source]["region"], "offset": area["offset"], "size": size}


def _update_slots(parts, main, erase):
    """Pair the factory application with an equal update slot and two record sectors."""
    slots = [p for p in parts.values() if p["type"] == "app" and p.get("subtype") == "ota"]
    records = [p for p in parts.values() if p["type"] == "data" and p.get("subtype") == "otadata"]
    if not slots and not records:
        return {}
    if len(slots) != 1 or len(records) != 1:
        raise ConfigError("ptab: an A/B layout needs one app/ota and one data/otadata partition")
    slot, record = slots[0], records[0]
    # The MPI alias shows the update slot at the link address of the factory slot. Its
    # unit is 1 KiB and the last unit can lie behind the window, so nothing else goes there.
    if (
        "exec" in slot
        or (slot.get("core") or "HCPU").upper() != "HCPU"
        or slot["region"] != main["region"]
        or slot["size"] != main["size"]
        or slot["offset"] != main["offset"] + main["size"]
    ):
        raise ConfigError(
            f"ptab.{slot['name']}: expected {main['size']:#x} bytes directly behind {main['name']}"
        )
    # BL2 programs a record with three address bytes.
    if (
        record["region"] != main["region"]
        or record["size"] != 2 * erase
        or record["offset"] + record["size"] > 1 << 24
    ):
        raise ConfigError(
            f"ptab.{record['name']}: expected two {erase:#x} sectors in the first 16 MiB"
        )
    return {"app": slot["name"], "data": record["name"]}


def bind_partitions(table, silicon, images, resources):
    """Check storage independently of RAM lifetimes, including partitions without images."""
    memory = silicon["memory"]
    parts = table["partitions"]
    try:
        slots = partition_slots(table)
    except ValueError as exc:
        raise ConfigError(f"ptab: {exc}") from exc
    if not {Slot.HCPU, Slot.BOOTLOADER, Slot.TABLE} <= slots.keys():
        raise ConfigError("NOR requires a bootloader, HCPU factory app and FTAB")
    main, boot, ftab = slots[Slot.HCPU], slots[Slot.BOOTLOADER], slots[Slot.TABLE]
    region = main["region"]
    flash = memory.get(region, {})
    if flash.get("type") != "nor" or "exec" in main:
        raise ConfigError("NOR requires an installed XIP factory application")
    if region not in CONTROLLERS:
        raise ConfigError(f"ptab: BL2 boots from NOR on {' or '.join(CONTROLLERS)}, not {region}")
    if ftab["offset"] != 0 or ftab["size"] < TABLE_SIZE:
        raise ConfigError(
            "ptab: expected ROM table at NOR offset zero with room for all descriptors"
        )
    if boot["exec_type"] != "ram" or boot["exec"]["region"] not in memory:
        raise ConfigError("NOR requires an SRAM bootloader execution window")
    if sum(p.get("subtype") == "calibration" for p in parts.values()) > 1:
        raise ConfigError("ptab: multiple calibration partitions")
    if set(images) != {"bootloader", "app"}:
        raise ConfigError("NOR requires bootloader and app images")
    for device in table["memory"]:
        key = memory_region(device)
        fitted = memory.get(key)
        size = parse_size(device.get("size", 0))
        if not fitted or device["type"] != fitted["type"] or size not in (0, fitted["size"]):
            raise ConfigError(f"ptab: {key} geometry differs from the board")

    erase = resources.board["nor"]["erase_size"]
    table.update(storage=region, base=flash["views"]["hcpu"], size=flash["size"], erase_size=erase)
    table["bindings"] = {"ftab": ftab["name"], "app": main["name"], "bootloader": boot["name"]}
    update = _update_slots(parts, main, erase)
    if update:
        table["ota"] = update
        table["bindings"]["otadata"] = update["data"]
    data_roles = {"bootloader": "bootloader_ram_data", "app": "hcpu_ram_data"}
    for name, part in parts.items():
        source = canonical_region(part["region"])
        bank = memory.get(source)
        if not bank or bank["type"] != part["memory_type"]:
            raise ConfigError(f"ptab.{name}: unknown or incompatible storage {source}")
        if part["size"] <= 0:
            raise ConfigError(f"ptab.{name}: empty partition")
        if bank["type"] == "nor":
            if source != region or part["offset"] % erase or part["size"] % erase:
                raise ConfigError(f"ptab.{name}: expected {region} and {erase:#x} erase alignment")
            if part["address"] != flash["views"]["hcpu"] + part["offset"]:
                raise ConfigError(f"ptab.{name}: incorrect flash view")
        elif part["type"] != "data" or part.get("subtype") != "ram":
            raise ConfigError(f"ptab.{name}: expected a RAM data window")
        # Code and live data are claimed once, by Resources.layout. A full
        # SiP PSRAM window describes the device that the heap driver owns.
        if part is main or name in data_roles.values():
            continue
        if bank["type"] == "psram" and part["offset"] == 0 and part["size"] == bank["size"]:
            continue
        resources.reserve(_span(part, memory, part["size"]), f"ptab.{name}")

    layouts = {}
    for name, code, lifetime in [("bootloader", boot, "boot"), ("app", main, "application")]:
        image = images[name]
        if image["core"] != "hcpu" or code.get("core", "HCPU").upper() != "HCPU":
            raise ConfigError(f"{name}: incompatible core for partition {code['name']}")
        if name == "bootloader" and image.get("runtime") != "baremetal":
            raise ConfigError("bootloader requires baremetal")
        data = parts.get(data_roles[name])
        if (
            not data
            or data.get("subtype") != "ram"
            or data["memory_type"] != "ram"
            or data.get("core", "HCPU").upper() != "HCPU"
        ):
            raise ConfigError(f"{name}: invalid data partition {data_roles[name]}")
        dest = code.get("exec", code)
        layouts[name] = {
            "lifetime": lifetime,
            "xip": code is main,
            "slot": {"offset": code["offset"], "size": code["size"]},
            "code": _span(dest, memory, code.get("exec_size", code["size"])),
            "ram": _span(data, memory, data["size"]),
        }
    return layouts
