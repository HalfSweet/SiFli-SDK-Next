"""Check, compile, assemble and disassemble programs for the Parallel Task Machine."""

import re
from pathlib import Path

import click
from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.errors import FatalError, UsageError

from components.ptm.ptmc import asm, driver, files
from components.ptm.ptmc.diag import InternalError, PtmcError
from components.ptm.ptmc.machine import disasm, isa

EXTENSION_ID = "ptm"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None


def read(module, source: str) -> str:
    """Read a source for ptmc.driver or ptmc.files, whose helpers have the same names."""
    try:
        module.stem(source)
    except ValueError as error:
        raise UsageError(str(error)) from None
    try:
        return module.read_source(source)
    except (OSError, UnicodeDecodeError) as error:
        raise FatalError(module.unreadable(source, error)) from None


def failed(source: str, text: str, count: int) -> FatalError:
    return FatalError(f"{text}\n\n{Path(source).name}: {count} error{'s' if count > 1 else ''}")


def compile_program(source: str, dynamic: bool) -> tuple[dict[str, str], str | None]:
    text = read(driver, source)
    try:
        return driver.build_source(text, source, dynamic=dynamic)
    except PtmcError as error:
        raise failed(
            source, driver.render_error(error, text, source), len(error.diagnostics)
        ) from None
    except InternalError as error:
        raise FatalError(f"internal error of ptmc, not of {Path(source).name}: {error}") from None


def write(generated: dict[str, str], out_dir: str) -> None:
    try:
        Path(out_dir).mkdir(parents=True, exist_ok=True)
        for path in files.write_files(generated, out_dir):
            click.echo(f"wrote {path}")
    except OSError as error:
        raise FatalError(f"cannot write the generated files to {out_dir}: {error}") from None


def check(ctx, source: str, dynamic: bool = False) -> None:
    compile_program(source, dynamic)
    click.echo(f"{Path(source).name}: no errors")


def build(ctx, source: str, out_dir: str = ".", dynamic: bool = False) -> None:
    generated, placed = compile_program(source, dynamic)
    if placed:
        click.echo(placed)
    write(generated, out_dir)


def assemble(ctx, source: str, out_dir: str = ".") -> None:
    text = read(files, source)
    try:
        program = asm.assemble(text)
    except asm.AsmError as error:
        raise failed(source, asm.render(error, text, source), len(error.diagnostics)) from None
    write(files.generate(program, source), out_dir)


def disassemble(ctx, words: tuple[str, ...]) -> None:
    values = []
    for text in words:
        match = re.fullmatch(r"(?:0[xX])?([0-9A-Fa-f]{1,8})[uU]?", text)
        if not match:
            raise UsageError(f"{text!r} is not an instruction word, such as 0x362F03E7")
        values.append(int(match.group(1), 16))
    bad = 0
    for address, word in enumerate(values):
        try:
            text = disasm.disassemble(word)
        except isa.DecodeError as error:
            text = f".word 0x{word:08X}  ; no instruction: {error.reason}"
            bad += 1
        click.echo(f"{address:4d}  {word:08X}  {text}")
    if bad:
        raise FatalError(f"{bad} of {len(values)} words cannot be decoded")


def register(registry: CommandRegistry) -> None:
    source = {"names": ["source"], "type": click.Path(exists=True, dir_okay=False)}
    dynamic = {
        "names": ["--dynamic"],
        "is_flag": True,
        "help": "Also compare the interpreters of ptmc on generated scenarios.",
    }
    out_dir = {
        "names": ["-o", "--out-dir"],
        "type": click.Path(file_okay=False),
        "default": ".",
        "metavar": "DIRECTORY",
        "help": "Directory for the generated files. Defaults to the working directory.",
    }
    registry.group(path="ptm", help="Compile, assemble and disassemble PTM programs.")
    registry.command(
        path="ptm/check",
        callback=check,
        help="Report the errors of a .ptm file without writing anything.",
        options=[dynamic],
        arguments=[source],
    )
    registry.command(
        path="ptm/build",
        callback=build,
        help="Compile a .ptm file into C source, header and listing.",
        options=[out_dir, dynamic],
        arguments=[source],
    )
    registry.command(
        path="ptm/asm",
        callback=assemble,
        help="Assemble a .pasm file into C source, header and listing.",
        options=[out_dir],
        arguments=[source],
    )
    registry.command(
        path="ptm/dis",
        callback=disassemble,
        help="Disassemble instruction words given in hexadecimal.",
        arguments=[{"names": ["words"], "required": True, "nargs": -1}],
    )
