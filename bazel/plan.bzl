"""Make graph-affecting configuration available before BUILD files are loaded."""

def _configure(ctx):
    uv = ctx.which("uv")
    if not uv:
        fail("Install uv to resolve product configuration")
    root = ctx.path(ctx.attr._project).dirname
    for src in [ctx.attr._project, ctx.attr.product] + ctx.attr._engine + ctx.attr.contracts.values():
        ctx.watch(ctx.path(src))

    # A target can load another example's BUILD file (e.g. shared sources).
    # Scope selection to the product package so only its plan is re-evaluated.
    package = ctx.attr.product.package
    suffix = "_" + package.replace("/", "_").upper() if package else ""
    # Tests can pin a mode or preset to build several variants of the same product together.
    preset = ctx.attr.preset or ctx.getenv("SIFLI_PRESET" + suffix, "")
    target = ctx.getenv("SIFLI_TARGET" + suffix, "")
    mode = ctx.attr.mode or ctx.getenv("SIFLI_MODE" + suffix, "")
    result = ctx.execute(
        [
            uv,
            "run",
            "--locked",
            "--isolated",
            "--python",
            ctx.read(Label("//:.python-version")).strip(),
            "python",
            "-B",
            "-m",
            "tools.emit",
            ctx.path(ctx.attr.product),
            json.encode({key: str(ctx.path(label)) for key, label in ctx.attr.contracts.items()}),
            preset,
            target,
            mode,
        ],
        working_directory = str(root),
        timeout = 300,
    )
    if result.return_code:
        fail("Cannot configure {}\n{}".format(ctx.attr.product, result.stderr))

    resolved = json.decode(result.stdout)
    if resolved["plan"]["board"] == None:
        # A new platform can supply another model for an existing part number.
        # Watch the SDK directory even for independent Bzlmod applications.
        ctx.watch_tree(root.get_child("components", "soc"))
    for src in resolved["inputs"]:
        ctx.watch(src)
    data = json.encode(resolved["plan"])
    ctx.file("plan.bzl", "PLAN = json.decode({})\n".format(repr(data)))
    ctx.file("plan.json", data + "\n")
    ctx.file("BUILD.bazel", 'exports_files(["plan.json"])\n')

configure_product = repository_rule(
    implementation = _configure,
    attrs = {
        "product": attr.label(mandatory = True, allow_single_file = [".yaml"]),
        "preset": attr.string(doc = "Resolve this specific preset independently of CLI selection."),
        "mode": attr.string(
            values = ["", "sram", "xip"],
            doc = "Pin this plan to a boot mode independently of CLI selection.",
        ),
        "contracts": attr.string_keyed_label_dict(
            allow_files = [".yaml"],
            doc = "Additional component names and source manifests supplied to this product.",
        ),
        "_project": attr.label(default = "//:pyproject.toml"),
        "_engine": attr.label_list(default = [
            "//:uv.lock",
            "//tools:config.schema.json",
            "//tools:config.py",
            "//tools:boot.py",
            "//tools:memory_plan.py",
            "//tools:resources.py",
            "//components/ftab:format.py",
            "//components/ftab:generate.py",
            "//components/nor:layout.py",
            "//components/ptab:address.py",
            "//components/ptab:defaults.py",
            "//components/ptab:header.py",
            "//components/ptab:model.py",
            "//components/ptab:overlay.py",
            "//components/ptab:project.py",
            "//components/ptab:resolve.py",
            "//components/ptab:validate.py",
            "//components/ptab:schema.json",
            "//components/silicon_schema:model.py",
            "//tools:yaml_io.py",
            "//tools:emit.py",
        ]),
    },
)
