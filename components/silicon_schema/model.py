"""Read the pinned SiliconSchema model for platform and partition resolution."""

import json
import re
import sys
from pathlib import Path

from jsonschema import Draft202012Validator
from referencing import Registry
from ruamel.yaml import YAML, YAMLError
from ruamel.yaml.comments import CommentedMap

from tools.resources import ConfigError

DATABASE = Path(__file__).resolve().parent / "upstream"


def _pinr_fields(pinr):
    # See SiliconSchema build.py. Keep exact bit ranges, including 56's non-byte fields.
    fields = {}
    for register, spec in pinr.get("registers", {}).items():
        prefix = re.sub(r"_?PINR\d?$", "", register)
        for name, field in spec["fields"].items():
            signal = name if "_" in name else f"{prefix}_{name}"
            fields[signal] = {"offset": spec["offset"], "bits": field["bits"]}
            if spec.get("owner") == "lpsys":
                fields[signal]["owner"] = "lpsys"
    return fields


def _routes(mux, pinr):
    """Expand direct, PINR, matrix and LCD interface selections by pad."""
    fields = _pinr_fields(pinr)
    peripheral = pinr.get("peripherals", {})
    matrix = mux.get("matrix", {})
    lcd = mux.get("lcdc_mux", {})
    interfaces = {s["function"]: s["modes"] for s in lcd.get("signals", [])}
    modes = {m["name"]: m["if_sel"] for m in lcd.get("modes", [])}
    routes = {}
    for pad in mux["pinmux"]:
        entries = mux["pinmux"].get(pad, [])
        if pad in matrix.get("pads", []):
            entries = entries + matrix["signals"]
        result = {}
        for entry in entries:
            func, select = entry["function"], entry["select"]
            if entry.get("pinr"):
                group = peripheral[func]
                for instance in group["instances"]:
                    signals = group.get("signals_by_instance", {}).get(
                        instance, group.get("signals", [])
                    )
                    for signal in signals:
                        name = f"{instance}_{signal}"
                        field = fields.get(name)
                        if field and (field.get("owner") == "lpsys") == pad.startswith("PB"):
                            # On 56, PINR takes precedence over legacy direct PB aliases.
                            result.setdefault(name, []).insert(0, {"select": select, "pinr": field})
            elif func in interfaces:
                for mode, signal in interfaces[func].items():
                    result.setdefault(signal, []).append(
                        {"select": select, "mode": mode, "if_sel": modes[mode]}
                    )
            else:
                result.setdefault(func, []).append({"select": select})
        if result:
            routes[pad] = result
    return routes


def models(root=DATABASE):
    available = sorted(p.parent.name for p in root.glob("chips/*/chip.yaml"))
    if not available:
        raise ConfigError(
            "SiliconSchema data is missing. Run the SDK installer or git submodule update --init."
        )
    return available


def part_model(part: str, candidates, inputs: set[Path], root=DATABASE):
    """Find an exact package in the supported catalogs without loading peripheral data."""
    matches = []
    for model in candidates:
        path = root / "chips" / model / "chip.yaml"
        inputs.add(path.resolve())
        try:
            # SiliconSchema uses YAML anchors for packages shared across variants.
            chip = YAML(typ="safe").load(path.read_text(encoding="utf-8-sig"))
            if any(v["part_number"] == part.upper() for v in chip["variants"]):
                matches.append(model)
        except (KeyError, TypeError, YAMLError, OSError, UnicodeError) as exc:
            raise ConfigError(f"SiliconSchema {model}: {exc}") from exc
    if len(matches) != 1:
        reason = "ambiguous" if matches else "unknown or unsupported"
        raise ConfigError(f"{reason} part {part} in SiliconSchema models {list(candidates)}")
    return matches[0]


class SiliconSchema:
    def __init__(self, model: str, root=DATABASE):
        self.root = root
        if not (root / "chips").is_dir():
            raise ConfigError(
                "SiliconSchema data is missing. Run the SDK installer or git submodule update --init."
            )
        self.inputs = set()
        if not re.fullmatch(r"[A-Za-z0-9_]+", model):
            raise ConfigError(f"invalid SiliconSchema model {model!r}")
        self.model = model
        try:
            self._load()
        except (
            KeyError,
            TypeError,
            AttributeError,
            YAMLError,
            OSError,
            UnicodeError,
            json.JSONDecodeError,
        ) as exc:
            raise ConfigError(f"SiliconSchema {model}: {exc}") from exc

    def _read(self, path, optional=False):
        self.inputs.add(path.resolve())
        if optional and not path.exists():
            return {}
        # Package pin lists are shared by anchor in this database.
        return YAML(typ="safe").load(path.read_text(encoding="utf-8-sig"))

    def _validate(self, name, data):
        path = self.root / "common/schema" / (name + ".schema.json")
        self.inputs.add(path.resolve())
        schema = json.loads(path.read_bytes())
        if name == "ram-config":
            # The 58 data uses retention_ram. The 57 errata describe an instruction
            # alias of the same bank. Extend the in-memory schema only.
            defs = schema["$defs"]
            defs["subsystem"]["properties"].setdefault("retention_ram", {"$ref": "#/$defs/ramBank"})
            region = defs["addressRegion"]["properties"]
            region.setdefault("code_offset", region["offset"])
        error = next(Draft202012Validator(schema, registry=Registry()).iter_errors(data), None)
        if error:
            raise ConfigError(f"{self.model} {name} {error.json_path}: {error.message}")

    def _load(self):
        chip = self._read(self.root / f"chips/{self.model}/chip.yaml")
        series = self.series = chip.pop("shared_pinmux")
        if not re.fullmatch(r"sf32lb[0-9]+", series):
            raise ConfigError(f"unexpected shared_pinmux {series}")
        directory = f"common/pinmux/{series}"
        mux = self._read(self.root / f"{directory}/pinmux.yaml")
        pinr = self._read(self.root / f"{directory}/pinr.yaml", optional=True)
        patch = self._read(self.root.parent / f"errata/{series}.yaml", optional=True)
        mux["pinmux"].update(patch.get("pinmux", {}))
        chip["pads"].update(patch.get("pads", {}))
        pin_overrides = dict(patch.get("package_pins", {}))
        # The mux also covers internal SiP pads absent from package pin lists.
        # Preserve duplicate selectors for code generation. The first route is
        # the preferred one (direct before matrix, primary before alternate).
        self.route_options = _routes(mux, pinr)
        self.routes = {
            pad: {name: options[0] for name, options in signals.items()}
            for pad, signals in self.route_options.items()
            if pad in chip["pads"]
        }
        for name, definition in chip["pads"].items():
            anchored = CommentedMap(definition)
            anchored.yaml_set_anchor(name, always_dump=True)
            chip["pads"][name] = anchored
        for pad, routes in self.routes.items():
            chip["pads"][pad]["functions"] = list(routes)
        # Upstream's series model represents each package pad as a YAML reference
        # to its expanded definition. Preserve the original names for pad queries.
        self.variants = {}
        variants = []
        for variant in chip["variants"]:
            number = variant["part_number"]
            if number in self.variants:
                raise ConfigError(f"{self.model}: duplicate part {number}")
            if overrides := pin_overrides.pop(number, None):
                # The source uses YAML aliases for package lists. Copy before
                # correcting one part so siblings retain their own pinout.
                unknown = overrides.keys() - {pin["number"] for pin in variant["pins"]}
                if unknown:
                    raise ConfigError(f"{number}: unknown package pin overrides {sorted(unknown)}")
                variant["pins"] = [
                    {**pin, "pad": overrides.get(pin["number"], pin["pad"])}
                    for pin in variant["pins"]
                ]
            self.variants[number] = variant
            pins = []
            seen = set()
            for pin in variant["pins"]:
                if pin["number"] in seen:
                    raise ConfigError(f"{number}: duplicate package pin {pin['number']}")
                seen.add(pin["number"])
                name = pin["pad"]
                if name not in chip["pads"]:
                    raise ConfigError(f"{number}: unknown package pad {name}")
                pins.append({**pin, "pad": chip["pads"][name]})
            variants.append({**variant, "pins": pins})
        if pin_overrides:
            raise ConfigError(f"{self.model}: unknown package overrides {sorted(pin_overrides)}")
        self.chip = {**chip, "variants": variants}
        self._validate("chip-series", self.chip)
        for kind in ("ram", "mpi", "sdmmc"):
            data = self._read(self.root / f"common/{kind}/{series}/{kind}.yaml")
            data.update(patch.get(kind, {}))
            self._validate(kind + "-config", data)
            setattr(self, kind, data if kind == "ram" else data[kind + "s"])

    def export(self, output):
        """Write upstream-compatible pad anchors and package references."""
        yaml = YAML()
        yaml.indent(mapping=2, sequence=4, offset=2)
        with output.open("w", encoding="utf-8") as stream:
            yaml.dump(self.chip, stream)

    def variant(self, part):
        try:
            return self.variants[part.upper()]
        except KeyError:
            raise ConfigError(f"{self.model}: unknown part {part}") from None

    def route(self, part, pad, function):
        variant = self.variant(part)
        pins = [p["number"] for p in variant["pins"] if p["pad"] == pad]
        if len(pins) != 1:
            raise ConfigError(f"{part}: {pad} is not a unique bonded pad on {variant['package']}")
        selection = self.routes.get(pad, {}).get(function)
        if selection is None:
            raise ConfigError(f"{part}: {pad} cannot route {function}")
        return {"pad": pad, "pin": pins[0], **selection}

    def memory(self, part, source, cores, external=None):
        """One physical extent per source. Aliases never multiply the installed capacity."""
        if external is None and source.endswith("_ram") and source[:-4] in self.ram:
            banks = self.ram[source[:-4]]["ram"]
            views = {}
            code_views = {}
            sizes = set()
            for core in cores:
                if not all(core in bank for bank in banks.values()):
                    continue
                spans = sorted((bank[core] for bank in banks.values()), key=lambda b: b["offset"])
                start = end = spans[0]["offset"]
                code_start = spans[0].get("code_offset", start)
                for bank in spans:
                    base = bank["offset"]
                    if base != end or bank.get("code_offset", base) - code_start != base - start:
                        raise ConfigError(f"{source}: non-contiguous {core} RAM at {base:#x}")
                    end += bank["size"]
                views[core] = start
                if code_start != start:
                    code_views[core] = code_start
                sizes.add(end - start)
            if len(sizes) != 1:
                raise ConfigError(f"{source}: no address view or incompatible RAM sizes")
            region = {"type": "ram", "size": sizes.pop(), "views": views}
            if code_views:
                region["code_views"] = code_views
            return region
        installed = [m for m in self.variant(part).get("memory", []) if m.get("mpi") == source]
        if external is not None:
            if installed:
                raise ConfigError(f"{part}: the package already has a device on {source}")
            installed = [external]
        if len(installed) != 1 or source not in self.mpi:
            raise ConfigError(f"{part}: missing or ambiguous memory {source}")
        memory, window = installed[0], self.mpi[source]
        size = memory["size"]
        bus = window["base"]
        run = window.get("xip") if memory["type"] == "nor" else bus
        if not run or size > min(bus["size"], run["size"]):
            raise ConfigError(f"{part}: {source} exceeds address window or has no XIP view")
        return {
            "type": memory["type"],
            "size": size,
            "sbus": bus["offset"],
            "views": {"hcpu": run["offset"]},
        }

    def resolve_board(self, board):
        """Materialize board references before the product-wide resource allocation."""
        part = board["part"]
        variant = self.variant(part)
        if board["soc"] != self.series + "x":
            raise ConfigError(f"{part}: series {self.series} incompatible with {board['soc']}")
        memory, routes, external = {}, {}, []
        for alias, spec in board["memory"].items():
            if "source" not in spec:
                continue
            source = spec["source"]
            if source in memory:
                raise ConfigError(f"duplicate physical memory {source}")
            device = None
            if "size" in spec:
                device = {"mpi": source, "type": spec["type"], "size": spec["size"]}
                external.append(device)
            region = self.memory(part, source, board["cores"], device)
            memory[source] = {"region": alias, **region}
            board["memory"][alias] = region
        for role, device in board.get("fixed", {}).items():
            for function, pad in device.pop("signals", {}).items():
                if function in routes:
                    raise ConfigError(f"board.fixed.{role}: duplicate signal {function}")
                routes[function] = self.route(part, pad, function)
                device.setdefault("pin", []).append(pad)
        for name, binding in board["bindings"].items():
            if binding["kind"] == "pin" and (match := re.fullmatch(r"P([AB])(\d+)", binding["id"])):
                port, index = match[1], int(match[2])
                gpio = f"GPIO_{port}{index}"
                function = binding.get("signal", "GPIO")
                route = self.route(part, binding["id"], gpio if function == "GPIO" else function)
                if binding["value"] != index:
                    raise ConfigError(f"bindings.{name}: GPIO number differs from {binding['id']}")
                if "signal" in binding:
                    binding["route"] = route
            elif "signal" in binding:
                raise ConfigError(f"bindings.{name}: signal needs a physical pad")
        return {
            "model": self.model,
            "series": self.series,
            "part_number": variant["part_number"],
            "package": variant["package"],
            "lifecycle": self.chip["lifecycle"],
            "installed_memory": variant.get("memory", []),
            **({"external_memory": external} if external else {}),
            "memory": memory,
            "routes": routes,
        }


if __name__ == "__main__":
    chip, output = map(Path, sys.argv[1:])
    try:
        SiliconSchema(chip.parent.name, chip.parents[2]).export(output)
    except ConfigError as exc:
        sys.exit(str(exc))
