#!/usr/bin/env python3
"""Generate the C source, header and listing of one PTM program for the build."""

import argparse
from pathlib import Path

from components.ptm.ptmc import asm, driver, files
from components.ptm.ptmc.diag import PtmcError


def generate(path: str) -> dict[str, str]:
    """Compile a .ptm file or assemble a .pasm file. ValueError carries the diagnostics."""
    module = files if path.endswith(files.SUFFIX) else driver
    module.stem(path)
    try:
        text = module.read_source(path)
    except (OSError, UnicodeDecodeError) as error:
        raise ValueError(module.unreadable(path, error)) from None
    try:
        if module is files:
            return files.generate(asm.assemble(text), path)
        return driver.compile_source(text, path)
    except asm.AsmError as error:
        raise ValueError(asm.render(error, text, path)) from None
    except PtmcError as error:
        raise ValueError(driver.render_error(error, text, path)) from None


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source")
    parser.add_argument("outputs", nargs=3, type=Path, metavar="output")
    args = parser.parse_args()
    try:
        generated = generate(args.source)
    except ValueError as error:
        raise SystemExit(str(error)) from None
    for path, text in zip(args.outputs, generated.values(), strict=True):
        path.write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
