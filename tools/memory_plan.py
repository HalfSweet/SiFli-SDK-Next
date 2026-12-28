"""Resolve bank ownership, MPU attributes, heap placement and DMA grants together."""

from .resources import ConfigError


def _devices(name, core, devices, resources):
    board = resources.board
    controllers = set()
    for key, device in devices.items():
        where = f"{name}.psram.{key}"
        binding = device["bindings"]["controller"]
        profile = board.get("psram_devices", {}).get(binding["alias"])
        if key == "sram" or not profile or not binding["value"] or binding["value"] in controllers:
            raise ConfigError(f"{where}: invalid PSRAM instance or controller {binding['alias']}")
        controllers.add(binding["value"])
        region = profile["region"]
        bank = board["memory"].get(region, {})
        if bank.get("type") != "psram" or core not in bank["views"]:
            raise ConfigError(f"{where}: {core} needs an installed PSRAM bank at {region}")
        # The destructive address-line probe touches the entire device, even
        # when the application elects to use only part of it as a heap.
        resources.reserve({"region": region, "offset": 0, "size": bank["size"]}, where)
        device["bank"] = {**profile, "base": bank["views"][core], "size": bank["size"]}


def _heaps(name, heaps, devices, ram, access):
    groups = {}
    by_device = {key: [] for key in devices}
    for key, heap in heaps.items():
        cfg = heap["config"]
        where = f"{name}.memory.{key}"
        region = cfg["region"]
        internal = region == "sram"
        if not internal and region not in devices:
            raise ConfigError(f"{where}: missing active PSRAM instance {region}")
        physical = ram["region"] if internal else devices[region]["bank"]["region"]
        allowed = access.get(physical, [])
        masters = sorted(cfg.get("masters", allowed if internal else []))
        cache = cfg.get("cache", "uncached" if internal else "write_back")
        reserved = cfg.get("reserved", bool(masters) and not internal)
        if internal and cache != "uncached":
            raise ConfigError(f"{where}: SRAM requires uncached access")
        if internal and masters != sorted(allowed):
            raise ConfigError(f"{where}: SRAM inherits DMA masters from the image RAM grant")
        if set(masters) - set(allowed):
            raise ConfigError(f"{where}: {physical} does not grant {masters}")
        if (masters and cache != "uncached") or (reserved and not masters):
            raise ConfigError(f"{where}: direct or reserved DMA needs uncached memory and masters")
        allocator = cfg.get("allocator")
        policy = (internal, cache, masters, reserved)
        if allocator and groups.setdefault(allocator, policy) != policy:
            raise ConfigError(f"{where}: incompatible policies for allocator {allocator}")
        heap["placement"] = {
            "size": cfg["size"],
            "cache": cache,
            "masters": masters,
            "reserved": reserved,
        }
        if not internal:
            by_device[region].append((key, heap["placement"]))
    return by_device


def _main_stack(name, image, heaps):
    """An automatic SRAM heap ends where the main stack begins. The linker measures it."""
    auto = [
        key
        for key, heap in heaps.items()
        if heap["config"]["region"] == "sram" and heap["config"]["size"] == "auto"
    ]
    regions = {key: heap["config"]["region"] for key, heap in heaps.items()}
    if "app_entry" in image["components"] and regions.get("heap", "sram") != "sram":
        if "sram" not in regions.values():
            raise ConfigError(
                f"{name}.memory.heap: this is the name of the default SRAM heap, "
                "give the PSRAM heap another name"
            )
    if len(auto) > 1:
        raise ConfigError(f"{name}.memory: only one SRAM heap can have size auto, found {auto}")
    if "ram" not in image:
        if "main_stack" in image:
            raise ConfigError(f"{name}: main_stack requires application RAM")
        return
    if auto:
        # A bare-metal application runs on the main stack. Kernels leave it to interrupts.
        limit = 16384 if image["runtime"] == "baremetal" else 4096
        default = max(2048, min(limit, image["ram"]["size"] // 4 & ~7))
    else:
        default = 2048
    image.setdefault("main_stack", default)
    image["auto_heap"] = bool(auto)


def _partition(device, pools, regions, grants, where):
    """Pack write-back heaps first, then uncached heaps. Never cross a bank."""
    remaining = device["size"] - sum(p["size"] for _, p in pools if p["size"] != "auto")
    auto = [p for _, p in pools if p["size"] == "auto"]
    if remaining < 0 or len(auto) > 1 or (auto and remaining < 4096):
        raise ConfigError(f"{where}: heap sizes exceed bank or ambiguous auto size")
    if auto:
        auto[0]["size"] = remaining
    base = device["base"]
    for key, pool in sorted(pools, key=lambda pair: (pair[1]["cache"] != "write_back", pair[0])):
        size = pool["size"]
        if size % 32:
            raise ConfigError(f"{where}: {key} needs a 32-byte aligned size")
        pool["base"] = base
        regions.append({"base": base, "size": size, "attr": pool["cache"]})
        if pool["masters"]:
            grants.append(
                {
                    "base": base,
                    "size": size,
                    "writable": True,
                    "masters": pool["masters"],
                    "external": True,
                    "bus_offset": 0,
                }
            )
        base += size
    # Unallocated bytes remain directly CPU-accessible but never DMA-granted.
    unused = device["base"] + device["size"] - base
    if unused:
        regions.append({"base": base, "size": unused, "attr": "uncached"})


def _mpu(name, image, policy, profile, memory, regions):
    if not profile:
        raise ConfigError(f"{name}: board has no MPU profile for {image['core']}")
    regions.extend({**r, "attr": "sram"} for r in profile["sram"])
    if image["xip"]:
        nor = memory[image["code"]["region"]]
        if nor.get("type") != "nor":
            raise ConfigError(f"{name}: expected a NOR XIP window")
        regions.append({"base": nor["views"][image["core"]], "size": nor["size"], "attr": "nor"})
    # Adjacent equal attributes can share an MPU slot. DMA grants and TLSF
    # physical pools still retain their original boundaries.
    merged = []
    end = 0
    for region in sorted(regions, key=lambda r: r["base"]):
        start, size = region["base"], region["size"]
        if start < end or (start | size) % 32 or size >= 2**32 or start + size > 2**32:
            raise ConfigError(f"{name}: invalid or overlapping MPU region {region}")
        if region["attr"] == "write_back" and not policy["config"]["data_cache"]:
            raise ConfigError(f"{name}: write-back heaps require data_cache")
        if merged and start == end and merged[-1]["attr"] == region["attr"]:
            merged[-1]["size"] += size
        else:
            merged.append(region)
        end = start + size
    for field in ("ram", "code"):
        if field == "code" and image["xip"]:
            continue
        span = image[field]
        if not any(
            r["attr"] == "sram"
            and r["base"] <= span["origin"]
            and span["origin"] + span["size"] <= r["base"] + r["size"]
            for r in merged
        ):
            raise ConfigError(f"{name}: MPU SRAM windows must cover {field}")
    if len(merged) > profile["slots"]:
        raise ConfigError(
            f"{name}: MPU needs {len(merged)} slots, only {profile['slots']} available"
        )
    policy["regions"] = merged


def _bus_offset(bank, core, span):
    """Distance from the core's view of a span to the address its bus masters drive."""
    return bank.get("sbus", bank["views"][core]) + span["offset"] - span["origin"]


def plan_memory(name, image, resources):
    """Derive the image's descriptors without adding build dependencies."""
    core = image["core"]
    board = resources.board
    cpu = board["cores"][core]
    access = cpu.get("dma_masters", {})
    instances = image["instances"]
    devices = instances.get("psram", {})
    policies = instances.get("mpu", {})
    if devices and not policies:
        raise ConfigError(f"{name}: PSRAM requires an MPU policy")
    if policies and "app_entry" not in image["components"]:
        raise ConfigError(f"{name}: MPU setup requires app_entry")
    grants = []
    for field in ("ram", "code"):
        span = image.get(field)
        if span and (masters := access.get(span["region"])):
            grants.append(
                {
                    "base": span["origin"],
                    "size": span["size"],
                    "writable": field == "ram",
                    "masters": masters,
                    "external": False,
                    "bus_offset": _bus_offset(board["memory"][span["region"]], core, span),
                }
            )
    _devices(name, core, devices, resources)
    heaps = instances.get("memory", {})
    if heaps and "ram" not in image:
        raise ConfigError(f"{name}: heap regions require application RAM")
    pools = _heaps(name, heaps, devices, image.get("ram"), access)
    _main_stack(name, image, heaps)
    regions = []
    for key, bank_pools in pools.items():
        _partition(devices[key]["bank"], bank_pools, regions, grants, f"{name}.psram.{key}")
    if policies:
        policy = next(iter(policies.values()))  # Exclusive controller claim.
        _mpu(name, image, policy, cpu.get("mpu"), board["memory"], regions)
    if grants:
        image["dma_grants"] = grants
