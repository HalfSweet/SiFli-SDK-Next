"""Product-wide ownership of physical resources and per-core address views."""

from collections import defaultdict

# Vector table alignment for each supported startup implementation.
CODE_ALIGNMENT = {"cortex_m33": 1024}

# The top of each image's RAM keeps data across a CPU reset. Startup neither
# loads nor clears it, and the initial stack starts below it.
RETAINED_SIZE = 256


class ConfigError(ValueError):
    """A configuration error with a path meaningful to the product author."""


class Resources:
    def __init__(self, board: dict, bundle_size: int | None):
        self.board = board
        self.bundle_size = bundle_size
        self.spans = defaultdict(list)
        self.owners = {}
        # Peripherals a ROM service borrows from its host before the ROM core starts.
        self.startup = {}
        for role, needs in board.get("fixed", {}).items():
            for kind, ids in needs.items():
                for physical in ids:
                    self._claim(f"{kind}:{physical}", f"board.fixed.{role}")
        for name, spec in board["memory"].items():
            for core, base in [*spec["views"].items(), *spec.get("code_views", {}).items()]:
                if core not in board["cores"] or base + spec["size"] > 2**32:
                    raise ConfigError(f"memory.{name}.views.{core}: invalid 32-bit address view")
                self._claim_span(f"window.{core}", base, spec["size"], 2**32, f"memory.{name}")
        # The output interface addresses pins by a flat integer on each core.
        # Aliases must agree in both directions. DMA channel numbers, by
        # contrast, are only unique within their own controller.
        pin_ids = {}
        pin_values = {}
        for alias, binding in board["bindings"].items():
            unknown = set(binding["cores"]) - board["cores"].keys()
            if unknown:
                raise ConfigError(f"bindings.{alias}: unknown cores {sorted(unknown)}")
            if binding["kind"] == "pin" and "signal" not in binding:
                pin_id, value = binding["id"], binding["value"]
                for core in binding["cores"]:
                    if (
                        pin_ids.setdefault((core, value), pin_id) != pin_id
                        or pin_values.setdefault((core, pin_id), value) != value
                    ):
                        raise ConfigError(
                            f"bindings.{alias}: inconsistent pin {pin_id}={value} on {core}"
                        )
        for name, spec in board.get("reserved", {}).items():
            self.reserve(spec, f"board.reserved.{name}", lifetime=spec.get("lifetime", "always"))

    def _claim_span(
        self, space: str, start: int, size: int, limit: int, owner: str, lifetime="always"
    ):
        if lifetime not in {"always", "boot", "application"}:
            raise ConfigError(f"{owner}: unknown memory lifetime {lifetime}")
        end = start + size
        if end > limit:
            raise ConfigError(f"{owner}: {space} [{start:#x}, {end:#x}) exceeds {limit:#x}")
        for lo, hi, other, active in self.spans[space]:
            # Only the irreversible handoff from BL2 to the application makes
            # a span reusable. Concurrent cores share the application phase.
            if {active, lifetime} == {"boot", "application"}:
                continue
            if start < hi and lo < end:
                raise ConfigError(
                    f"{space} conflict: {owner} [{start:#x}, {end:#x}) "
                    f"and {other} [{lo:#x}, {hi:#x})"
                )
        self.spans[space].append((start, end, owner, lifetime))

    def reserve(self, spec: dict, owner: str, *, lifetime="always") -> dict:
        region = spec["region"]
        memory = self.board["memory"].get(region)
        if memory is None:
            raise ConfigError(f"{owner}: unknown memory region {region}")
        self._claim_span(
            f"memory.{region}", spec["offset"], spec["size"], memory["size"], owner, lifetime
        )
        return memory

    def rom_extension(self, name: str, image: dict, images: dict) -> dict:
        """Allocate a callable extension, its ROM service and the host's load view."""
        service = self.board.get("rom_services", {}).get(image["rom"])
        parent = images.get(image["embedded_in"])
        if (
            not service
            or not parent
            or self.bundle_size is not None
            or "embedded_in" in parent
            or image["runtime"] != "baremetal"
        ):
            raise ConfigError(f"{name}: invalid ROM service or container")
        if image["core"] != service["core"] or parent["core"] != service["host"]:
            raise ConfigError(f"{name}: incompatible cores for {image['rom']}")
        code = service["code"]
        memory = self.reserve(code, f"{name}.code")
        views = memory["views"]
        if not {image["core"], parent["core"]}.issubset(views):
            raise ConfigError(f"{name}: ROM extension needs host and controller address views")
        owner = f"{name}.{image['rom']}"
        for region, spec in service["reserved"].items():
            self.reserve(spec, f"{owner}.{region}")
        for kind in ("peripheral", "dma"):
            for physical in service.get(kind, []):
                self._claim(f"{kind}:{physical}", owner)
        for physical in service.get("startup", []):
            self.startup[f"peripheral:{physical}"] = owner
        return {
            "embedded_in": image["embedded_in"],
            "rom": image["rom"],
            "clock_hz": service["clock_hz"],
            "code": {**code, "origin": views[image["core"]] + code["offset"]},
            "load": views[parent["core"]] + code["offset"],
            "reserved": service["reserved"],
        }

    def layout(self, name: str, image: dict) -> dict:
        core = image["core"]
        slot = image["slot"]
        if slot["offset"] % 4 or slot["size"] % 4:
            raise ConfigError(f"{name}.slot: offset and size must be word aligned")
        if self.bundle_size is not None:
            self._claim_span(
                "bundle", slot["offset"], slot["size"], self.bundle_size, f"{name}.slot"
            )
        result = {"slot": slot}
        lifetime = image.get("lifetime", "always")
        if lifetime != "always":
            result["lifetime"] = lifetime
        for field in ("code", "ram"):
            owner = f"{name}.{field}"
            spec = image[field]
            # XIP storage remains occupied across every boot stage.
            xip_code = field == "code" and image.get("xip")
            active = "always" if xip_code else lifetime
            memory = self.reserve(spec, owner, lifetime=active)
            if memory.get("type") == "psram":
                raise ConfigError(f"{owner}: PSRAM is unavailable during C startup")
            if core not in memory["views"]:
                raise ConfigError(f"{owner}: {core} cannot access {spec['region']}")
            if memory.get("type") == "nor" and not xip_code:
                raise ConfigError(f"{owner}: only XIP code may use NOR")
            base = memory["views"][core]
            align = 16
            if field == "code":
                base = memory.get("code_views", {}).get(core, base)
                align = CODE_ALIGNMENT[self.board["cores"][core]["processor"]]
            origin = base + spec["offset"]
            if origin % align or spec["size"] % 16:
                raise ConfigError(f"{owner}: expected origin aligned to {align}, size to 16")
            self._claim_span(f"view.{core}", origin, spec["size"], 2**32, owner, active)
            result[field] = {**spec, "origin": origin}
        ram = result["ram"]
        if ram["size"] <= RETAINED_SIZE:
            raise ConfigError(f"{name}.ram: expected more than {RETAINED_SIZE} bytes")
        end = ram["origin"] + ram["size"]
        result["retained"] = {"origin": end - RETAINED_SIZE, "size": RETAINED_SIZE}
        return result

    def _claim(self, key, use):
        if key in self.owners:
            raise ConfigError(f"{key} conflict: {use} and {self.owners[key]}")
        self.owners[key] = use

    def bind(self, alias: str, kind: str, core: str, owner: str, *, signal=None) -> dict:
        binding = self.board["bindings"].get(alias)
        if not binding or binding["kind"] != kind:
            raise ConfigError(f"{owner}: unknown {kind} binding {alias!r}")
        if core not in binding["cores"]:
            raise ConfigError(f"{owner}: {core} cannot access {kind} {alias}")
        if binding.get("signal") != signal:
            raise ConfigError(f"{owner}: {alias} does not supply {signal or 'a logical pin'}")
        key = f"{kind}:{binding['id']}"
        self._claim(key, f"{owner} ({alias})")
        result = {"alias": alias, "resource": key, "value": binding["value"]}
        if signal:
            result["route"] = binding["route"]
        return result

    def forbidden_symbols(self, name: str, image: dict, images: dict) -> dict:
        """Map driver descriptors this image may not link to the reason."""
        if images[name].get("lifetime") == "boot":
            return {}  # BL2 stops before the application and any ROM service start.
        result = {}
        for alias, binding in self.board["bindings"].items():
            if "symbol" not in binding or image["core"] not in binding["cores"]:
                continue
            key = f"{binding['kind']}:{binding['id']}"
            owner = self.owners.get(key)
            declare = f"declare {alias} in images.{name}.peripherals"
            if owner:
                holder = owner.partition(".")[0]
                if holder != name and holder in images:
                    result[binding["symbol"]] = f"{key} belongs to {owner}"
            elif key in self.startup:
                result[binding["symbol"]] = (
                    f"{self.startup[key]} uses {key} while it starts, "
                    f"{declare} and open it afterwards"
                )
            elif "peripherals" in image:
                result[binding["symbol"]] = f"{key} has no owner, {declare}"
        return result
