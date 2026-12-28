"""Resolve component instances. Bazel alone resolves transitive build dependencies."""

import json
from dataclasses import dataclass, field
from functools import cache
from pathlib import Path

import celpy
from celpy import celtypes
from jsonschema import Draft202012Validator, SchemaError
from referencing import Registry
from referencing.exceptions import Unresolvable

from components.nor.layout import bind_partitions
from components.ptab.project import product_table
from components.silicon_schema.model import SiliconSchema, part_model

from .boot import boot_product
from .memory_plan import plan_memory
from .resources import ConfigError, Resources
from .yaml_io import read_yaml

ROOT = Path(__file__).resolve().parents[1]
BOARDS = Path("components/boards")
SCHEMA = json.loads(Path(__file__).with_name("config.schema.json").read_text(encoding="utf-8"))


def validate(value, schema: dict, where: str):
    # A component cannot trigger implicit network access through a schema reference.
    try:
        error = next(Draft202012Validator(schema, registry=Registry()).iter_errors(value), None)
    except Unresolvable as exc:
        raise ConfigError(f"{where}: unresolved JSON Schema reference {exc.ref!r}") from exc
    if error:
        location = ".".join([where, *map(str, error.absolute_path)])
        raise ConfigError(f"{location}: {error.message}")


def preset_path(product_path: Path, name: str) -> Path:
    """Resolve an existing preset inside this product's configs directory."""
    validate(name, SCHEMA["$defs"]["id"], "preset name")
    path = product_path.parent / "configs" / f"{name}.yaml"
    if path.parent.is_symlink() or path.is_symlink():
        raise ConfigError(f"{path}: preset must be local to the product")
    if not path.is_file():
        raise ConfigError(f"{path}: unknown preset {name!r}")
    return path


def board_names(*roots: Path) -> list[str]:
    """List the board profiles in the SDK, or in every given root."""
    profiles = (path for root in roots or (ROOT,) for path in (root / BOARDS).glob("*/board.yaml"))
    return sorted({path.parent.name for path in profiles})


def target_choice(
    name: str, root: Path = ROOT, project: Path | None = None
) -> tuple[str | None, str | None]:
    """Return the board or exact part to use instead of the product's declared target."""
    value = name.lower()
    validate(value, SCHEMA["$defs"]["board_name"], "target")
    boards = board_names(root, project or root)
    if value in boards:
        return value, None
    if value.startswith("sf32") and "-" not in value:
        # Resolve the full part against SiliconSchema in Resolver.profile.
        return None, value
    raise ConfigError(
        f"Unknown target {name!r}. Choose a board ({', '.join(boards)}) "
        "or an exact part number such as SF32LB52JUD6."
    )


def merge(base: dict, override: dict) -> dict:
    """Maps merge recursively. Scalars and sequences replace one another as a unit."""
    data = base.copy()
    for key, value in override.items():
        if isinstance(value, dict) and isinstance(base.get(key), dict):
            data[key] = merge(base[key], value)
        else:
            data[key] = value
    return data


@cache
def _program(expr: str):
    env = celpy.Environment()
    return env.program(env.compile(expr))


def evaluate(expr: str, env: dict, where: str, expected=None):
    try:
        result = _program(expr).evaluate({key: celpy.json_to_cel(v) for key, v in env.items()})
    except (celpy.CELParseError, celpy.CELEvalError, ValueError, TypeError, OverflowError) as exc:
        reason = str(exc.args[0]).split(" (in activation")[0] if exc.args else str(exc)
        raise ConfigError(f"{where}: CEL {expr!r}: {reason}") from exc
    types = {celtypes.BoolType: bool, celtypes.IntType: int, celtypes.StringType: str, str: str}
    convert = types.get(type(result))
    if convert is None or (expected and convert is not expected):
        label = expected.__name__ if expected else "bool, int or string"
        raise ConfigError(f"{where}: CEL {expr!r} must return {label}")
    return convert(result)


@dataclass
class Resolution:
    plan: dict
    menu: dict = field(default_factory=dict)
    inputs: set[Path] = field(default_factory=set)
    run_timeout_s: int | None = None


def validate_composition(name, components, *, rom, runtime):
    """Check image-wide contracts before emitting a plan or a linker script."""
    layouts = [kind for kind, link in components.items() if "layout" in link]
    entries = [kind for kind, link in components.items() if "entry" in link]
    if len(layouts) != 1:
        raise ConfigError(f"{name}: expected one linker layout, found {layouts}")
    if len(entries) > 1:
        raise ConfigError(f"{name}: multiple entry components {entries}")
    if components[layouts[0]].get("rom") != rom:
        raise ConfigError(f"{name}: {layouts[0]} is incompatible with ROM service {rom}")
    if not entries and runtime != "baremetal":
        raise ConfigError(f"{name}: a scheduled image needs an entry component")
    registries = {}
    for kind, link in components.items():
        for key in ("rom_lists", "ram_lists"):
            for registry in link.get(key, []):
                if registry in registries:
                    raise ConfigError(
                        f"{name}: linker list {registry} claimed by {registries[registry]} and {kind}"
                    )
                registries[registry] = kind


def default_heap(product):
    """Give each application entry the rest of its SRAM unless the image configures an SRAM heap."""
    images = {}
    for name, image in product["images"].items():
        components = image["components"]
        heaps = components.get("memory", {}).values()
        if "app_entry" in components and all(h.get("region", "sram") != "sram" for h in heaps):
            # Region and policy defaults of a board or preset are meant for the declared heaps.
            heap = {"region": "sram", "cache": "uncached"}
            image = merge({"components": {"memory": {"heap": heap}}}, image)
        images[name] = image
    return {**product, "images": images}


class Resolver:
    def __init__(self, root=ROOT, contracts: dict[str, Path] | None = None):
        self.root = root
        self.product_dir = root
        self.extra_contracts = contracts or {}
        self.result = Resolution({})
        self.contracts = {}

    def load(self, path: Path, kind: str, data=None):
        self.result.inputs.add(path.resolve())
        if data is None:
            data = read_yaml(path)
        if kind == "product" and isinstance(data, dict) and ("board" in data) == ("part" in data):
            raise ConfigError(f"{path}: expected exactly one of board or part")
        validate(data, {"$defs": SCHEMA["$defs"], "$ref": f"#/$defs/{kind}"}, str(path))
        return data

    def _preset(self, path, product, name, data):
        if name is None:
            name = product.get("preset")
        if name is None:
            if data is not None:
                raise ConfigError("preset_data requires a selected preset")
            return {}
        selected = self.load(preset_path(path, name), "preset", data)
        # Presets configure existing instances. A recursive merge alone would
        # silently introduce new components or images on a spelling error.
        for image, patch in selected.get("images", {}).items():
            where = f"preset.{name}.images.{image}"
            if image not in product["images"]:
                raise ConfigError(f"{where}: unknown image")
            components = product["images"][image]["components"]
            for kind, instances in patch.get("components", {}).items():
                if kind not in components:
                    raise ConfigError(f"{where}.{kind}: unknown component")
                for key in instances:
                    if key not in components[kind]:
                        raise ConfigError(f"{where}.{kind}.{key}: unknown instance")
        self.result.plan["preset"] = name
        return selected

    def contract(self, kind: str):
        """Resolve one direct request. Never parse BUILD files or walk dependencies."""
        if kind in self.contracts:
            return self.contracts[kind]
        relative = Path("components") / kind
        sdk, local = self.root / relative, self.product_dir / relative

        def exists(folder):
            # Additions can change a package from plain to configured, or shadow it.
            files = (folder / "component.yaml", folder / "BUILD.bazel")
            self.result.inputs.update(p.resolve() for p in files)
            return any(p.is_file() for p in files)

        builtin, project = exists(sdk), exists(local)
        extra = self.extra_contracts.get(kind)
        if builtin and (extra or (local != sdk and project)):
            raise ConfigError(f"{kind}: component conflicts with SDK contract {sdk}")
        folder = sdk if builtin else local
        path = folder / "component.yaml"
        if extra and project and extra.resolve() != path.resolve():
            raise ConfigError(f"{kind}: conflicting local and external contracts")
        if not builtin and not project and not extra:
            raise ConfigError(
                f"{kind}: unknown component, expected {relative}/BUILD.bazel or component.yaml"
            )
        manifest = self.load(extra or path, "component") if extra or path.is_file() else {}
        if "schema" in manifest:
            try:
                Draft202012Validator.check_schema(manifest["schema"])
            except SchemaError as exc:
                raise ConfigError(f"{path}: invalid JSON Schema: {exc.message}") from exc

        # Plain Bazel packages need no empty manifest. A configuration-only
        # contract (such as an application-local pin binding) needs no library.
        link = manifest.get("link", {}).copy()
        if (folder / "BUILD.bazel").is_file():
            link.setdefault("target", kind)
            for key in ("target", "entry", "layout"):
                if key in link:
                    link[key] = f"//components/{kind}:{link[key]}"
            if not builtin:
                link["local"] = True
        elif link:
            raise ConfigError(f"{kind}: link metadata requires {relative}/BUILD.bazel")
        self.contracts[kind] = {**manifest, "link": link}
        return self.contracts[kind]

    @staticmethod
    def check(manifest, env, where):
        for check in manifest.get("checks", []):
            if not evaluate(check["assert"], env, where, bool):
                raise ConfigError(f"{where}: {check['message']} ({check['assert']})")

    def board_folder(self, name: str) -> Path:
        """SDK and project boards share one namespace, like component contracts."""
        folders = dict.fromkeys(root / BOARDS / name for root in (self.root, self.product_dir))
        # Watch absent candidates too. A new profile can supply or shadow this board.
        self.result.inputs.update((folder / "board.yaml").resolve() for folder in folders)
        found = [folder for folder in folders if (folder / "board.yaml").is_file()]
        if len(found) > 1:
            raise ConfigError(f"{name}: board conflicts with SDK board {found[0]}")
        if not found:
            expected = (BOARDS / name / "board.yaml").as_posix()
            raise ConfigError(f"{name}: unknown board, expected {expected}")
        return found[0]

    def platform(self, soc):
        """Read the SoC's supported cores, handoff, memory and resource contracts."""
        validate(soc, SCHEMA["$defs"]["id"], "soc")
        return self.load(self.root / "components/soc" / soc / "platform.yaml", "platform")

    def profile(self, name=None, *, part=None):
        """Compose platform and optional board data before materializing memory sources."""
        if (name is None) == (part is None):
            raise ConfigError("expected exactly one of board or part")
        root = self.root / "components"
        if name is not None:
            validate(name, SCHEMA["$defs"]["board_name"], "board")
            board = self.load(self.board_folder(name) / "board.yaml", "board")
            soc = board["soc"]
            profiles = {soc: self.platform(soc)}
            part = board.get("part")
        else:
            validate(part, SCHEMA["$defs"]["part"], "part")
            board = {"part": part}
            # Only SoCs with an SDK platform can satisfy a part-only request.
            # Input tracking includes each candidate catalog and platform.
            profiles = {
                path.parent.name: self.platform(path.parent.name)
                for path in sorted((root / "soc").glob("*/platform.yaml"))
            }

        candidates = {}
        for soc, platform in profiles.items():
            for model in platform.pop("models", []):
                if model in candidates:
                    raise ConfigError(f"SiliconSchema model {model} belongs to multiple platforms")
                candidates[model] = soc
        if part is not None:
            model = part_model(
                part, candidates, self.result.inputs, root / "silicon_schema/upstream"
            )
            board.update(model=model, soc=candidates[model], part=part.lower())
        elif candidates:
            raise ConfigError(f"{name}: a physical board requires a part")

        platform = profiles[board["soc"]]
        for key in ("memory", "bindings"):
            collision = platform[key].keys() & board.get(key, {}).keys()
            if collision:
                raise ConfigError(f"{name}: board redefines platform {key} {sorted(collision)}")
        for core, values in board.get("cores", {}).items():
            if core not in platform["cores"]:
                raise ConfigError(f"{name}: unknown core {core}")
            cpu = platform["cores"][core]
            if "capabilities" in values:
                merged = cpu.get("capabilities", []) + values["capabilities"]
                values["capabilities"] = list(dict.fromkeys(merged))
            for region in values.get("dma_masters", {}):
                if region not in board.get("memory", {}) or region in cpu.get("dma_masters", {}):
                    raise ConfigError(f"{name}: DMA grants require board memory {region}")
        return merge(platform, board)

    def board(self, name):
        return self.target(name)

    def target(self, name=None, *, part=None):
        """Resolve a board or concrete part to the same product-wide resource model."""
        board = self.profile(name, part=part)
        if "model" in board:
            schema = SiliconSchema(board["model"], self.root / "components/silicon_schema/upstream")
            self.silicon_schema = schema
            self.result.inputs.update(schema.inputs)
            self.result.plan["silicon"] = schema.resolve_board(board)
        elif (
            any("source" in m for m in board["memory"].values())
            or any("signals" in fixed for fixed in board.get("fixed", {}).values())
            or any("signal" in binding for binding in board["bindings"].values())
        ):
            raise ConfigError(f"{name}: memory sources and signals need a SiliconSchema model")
        return board

    def instance(self, kind, name, context, resources, layers):
        manifest = self.contract(kind)
        schema = manifest["schema"]
        props = schema["properties"]
        where = f"{context['image']}.{kind}.{name}"
        defaults = {key: spec["default"] for key, spec in props.items() if "default" in spec}
        config = defaults
        sources = dict.fromkeys(defaults, "component")
        for source, overrides in layers:
            config = merge(config, overrides)
            sources.update(dict.fromkeys(overrides, source))
        validate(config, schema, where)
        active = config.get("enabled", True)
        if type(active) is not bool:
            raise ConfigError(f"{where}.enabled: expected boolean")

        derived = {}
        env = {**context, "cfg": config, "derived": derived}
        if active:
            for rule in manifest.get("derive", []):
                key = rule["name"]
                if key in derived or key in config:
                    raise ConfigError(f"{where}: duplicate derived field {key}")
                derived[key] = evaluate(rule["expr"], env, f"{where}.{key}")
            self.check(manifest, env, where)

        for key, spec in props.items():
            if key not in config or (not active and key != "enabled"):
                continue
            if "x-visible-if" in spec and not evaluate(spec["x-visible-if"], env, where, bool):
                continue
            self.result.menu[f"{where}.{key}"] = {
                "value": config[key],
                "source": sources[key],
                "title": spec.get("title", key),
            }
        if not active:
            return None
        features = [
            f"{kind}.{key}"
            for key, expr in manifest.get("features", {}).items()
            if evaluate(expr, env, where, bool)
        ]
        claims = {}
        for key, claim in manifest.get("claims", {}).items():
            if "when" in claim and not evaluate(claim["when"], env, where, bool):
                continue
            alias = evaluate(claim["bind"], env, where, str)
            claims[key] = resources.bind(
                alias, claim["kind"], context["core"], f"{where}.{key}", signal=claim.get("signal")
            )
        return {"config": config, "derived": derived, "bindings": claims, "features": features}

    def resolve(
        self, path: Path, product=None, *, preset=None, preset_data=None, target=None, mode=None
    ) -> Resolution:
        self.result = Resolution({})
        self.contracts.clear()
        self.product_dir = path.parent
        product = default_heap(self.load(path, "product", product))
        selected = self._preset(path, product, preset, preset_data)
        overrides = selected.get("images", {})
        # ROM extensions and boot partitions check runtime during layout.
        # Apply instance settings later in layer order, tracking field sources.
        runtimes = {
            name: {"runtime": patch["runtime"]}
            for name, patch in overrides.items()
            if "runtime" in patch
        }
        if runtimes:
            product = merge(product, {"images": runtimes})
        # The serial observer's deadline has no effect on firmware identity.
        self.result.run_timeout_s = product.get("run_timeout_s")
        board_id, part = product.get("board"), product.get("part")
        if target is not None:
            board_id, part = target_choice(target, self.root, self.product_dir)
        board = self.target(board_id, part=part)
        folder = constraint = None
        if board_id is not None:
            folder = self.board_folder(board_id)
            constraint = {"target": f"//components/boards/{board_id}:{board_id}"}
            if folder.parents[2] != self.root:
                constraint["local"] = True
        product = boot_product(
            product, board, mode, self.product_dir, self.result.inputs, self.load
        )
        self.result.plan["mode"] = product["mode"]
        layers = [("board", board.get("defaults", {})), ("preset", selected.get("defaults", {}))]
        # A board may provide defaults for optional components absent from this product.
        requested = {kind for image in product["images"].values() for kind in image["components"]}
        for source, defaults in layers:
            for kind, data in defaults.items():
                if kind not in requested:
                    if source == "preset":
                        raise ConfigError(f"preset.defaults.{kind}: unknown component")
                    continue
                schema = self.contract(kind).get("schema")
                if schema is None:
                    raise ConfigError(f"{source}.{kind}: component has no settings")
                validate(
                    data,
                    {
                        "$defs": schema.get("$defs", {}),
                        "properties": schema["properties"],
                        "additionalProperties": False,
                    },
                    f"{source}.{kind}",
                )
        resources = Resources(board, product.get("bundle_size"))
        layouts = {}
        roots = {}
        host_capabilities = {}
        for name, image in product["images"].items():
            if "embedded_in" in image:
                layouts[name] = resources.rom_extension(name, image, product["images"])
                service = board["rom_services"][image["rom"]]
                host_capabilities.setdefault(image["embedded_in"], []).extend(
                    service.get("host_capabilities", [])
                )
                continue
            roots[name] = image
        if product["mode"] == "xip":
            silicon = self.result.plan.get("silicon")
            if not silicon:
                raise ConfigError("ptab requires a SiliconSchema model")
            table = product_table(
                self.product_dir,
                folder,
                board,
                self.silicon_schema,
                self.result.inputs,
                validate,
                silicon.get("external_memory", ()),
            )
            layouts.update(bind_partitions(table, silicon, roots, resources))
            self.result.plan["ptab"] = table
        else:
            self.result.plan["bundle_size"] = product["bundle_size"]
        images = {}
        for name, image in sorted(product["images"].items()):
            patch = overrides.get(name, {})
            core = image["core"]
            cpu = board["cores"][core]
            runtime = image.get("runtime", "freertos")
            if runtime not in cpu["runtimes"]:
                raise ConfigError(f"{name}: {core} cannot run {runtime}, choose {cpu['runtimes']}")
            source = "application" if "runtime" in image else "default"
            if name != "bootloader":
                self.result.menu[f"{name}.runtime"] = {
                    "value": runtime,
                    "source": "preset" if "runtime" in patch else source,
                    "title": "Runtime (" + ", ".join(cpu["runtimes"]) + ")",
                }
            context = {
                "image": name,
                "core": core,
                "runtime": runtime,
                "xip": layouts.get(name, {}).get("xip", False),
                "capabilities": cpu.get("capabilities", []) + host_capabilities.get(name, []),
            }
            if "embedded_in" in image:
                layout = layouts[name]
            else:
                layout = resources.layout(name, {**image, **layouts.get(name, {})})
            for alias in image.get("peripherals", []):
                resources.bind(alias, "peripheral", core, f"{name}.peripherals")
            instances = {}
            features = set()
            components = {}
            for kind, entries in sorted(image["components"].items()):
                manifest = self.contract(kind)
                defaults = [(source, layer.get(kind, {})) for source, layer in layers]
                changes = patch.get("components", {}).get(kind, {})
                if "schema" not in manifest:
                    if entries:
                        raise ConfigError(f"{name}.{kind}: component has no instances")
                    self.check(manifest, context, f"{name}.{kind}")
                elif not entries:
                    raise ConfigError(
                        f"{name}.{kind}: component needs an instance, such as {kind}: {{main: {{}}}}"
                    )
                for instance_name, values in sorted(entries.items()):
                    settings = [
                        *defaults,
                        ("application", values),
                        ("preset", changes.get(instance_name, {})),
                    ]
                    instance = self.instance(kind, instance_name, context, resources, settings)
                    if instance:
                        instances.setdefault(kind, {})[instance_name] = instance
                        features.update(instance["features"])
                if "schema" not in manifest or kind in instances:
                    components[kind] = manifest["link"]
            validate_composition(name, components, rom=image.get("rom"), runtime=runtime)
            images[name] = {
                "core": core,
                "runtime": runtime,
                "processor": cpu["processor"],
                "abi": cpu["abi"],
                "clock_hz": cpu["clock_hz"],
                "xip": context["xip"],
                **layout,
                **({"main_stack": image["main_stack"]} if "main_stack" in image else {}),
                "components": components,
                "instances": instances,
                "features": sorted(features),
            }
            plan_memory(name, images[name], resources)
        # Every claim is known here, so one image's drivers can be checked against all owners.
        for name, image in images.items():
            forbidden = resources.forbidden_symbols(name, product["images"][name], images)
            if forbidden:
                image["forbidden_symbols"] = forbidden
        self.result.plan = {
            **self.result.plan,
            "format": 1,
            "board": board_id,
            "board_constraint": constraint,
            "soc": board["soc"],
            "part": board.get("part"),
            "images": images,
            "owners": {k: f"{v} (startup)" for k, v in resources.startup.items()}
            | resources.owners,
            "reserved": board.get("reserved", {}),
        }
        return self.result
