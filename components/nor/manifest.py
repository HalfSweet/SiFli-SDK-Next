"""Describe the exact bytes to program separately from ptab partition capacities."""

import hashlib
import json
import sys
from pathlib import Path


def blank_records(plan):
    """Programming slot A also erases the update records, which selects slot A."""
    table = plan["ptab"]
    name = table["bindings"].get("otadata")
    return {"otadata": b"\xff" * table["partitions"][name]["size"]} if name else {}


def describe(plan, files):
    table = plan["ptab"]
    partitions = {key: table["partitions"][value] for key, value in table["bindings"].items()}
    files = dict(files)
    embedded = {}
    for name, image in plan["images"].items():
        if "embedded_in" not in image:
            continue
        owner = image["embedded_in"]
        raw = files.pop(name)
        container = files[owner]
        if not raw or container.count(raw) != 1:
            raise ValueError(f"{name}: expected a single matching payload in {owner}")
        embedded[name + ".bin"] = {
            "container": owner + ".bin",
            "offset": container.index(raw),
            "load": image["load"],
            "length": len(raw),
            "sha256": hashlib.sha256(raw).hexdigest(),
        }
    if set(files) != set(partitions):
        raise ValueError("flash files do not match the ptab roles")
    return {
        "format": 1,
        **({"embedded": embedded} if embedded else {}),
        "board": plan["board"],
        # Series name, spelled as sftool expects it.
        "chip": plan["soc"].removesuffix("x").upper(),
        "part": table["chip"],
        "storage": table["storage"],
        "base": table["base"],
        "size": table["size"],
        "erase_size": table["erase_size"],
        "runtime": plan["images"]["app"]["runtime"],
        "files": {
            name + ".bin": {
                "address": partitions[name]["address"],
                "length": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
            }
            for name, data in files.items()
        },
    }


def main(plan, output, *paths):
    files = {path.stem: path.read_bytes() for path in paths}
    product = json.loads(plan.read_bytes())
    for name, data in blank_records(product).items():
        files[name] = data
        output.with_name(name + ".bin").write_bytes(data)
    layout = describe(product, files)
    output.write_text(json.dumps(layout, sort_keys=True, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
