"""Compress images for the EZIP decoder."""

from pathlib import Path

import click
from sdk_py_actions.cli import CommandRegistry
from sdk_py_actions.errors import FatalError

EXTENSION_ID = "ezip"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None

FORMATS = ("auto", "rgb565", "argb8565", "rgb888", "argb8888", "l8", "a8", "al88")
WINDOWS = {"sf32lb52x": 8192, "sf32lb57x": 2048, "sf32lb58x": 8192}


def compress(
    ctx,
    images: tuple[str, ...],
    out_dir: str = ".",
    format: str = "auto",
    soc: str | None = None,
    block_rows: int = 0,
    effort: str = "2",
    clear_transparent: bool = False,
    binary: bool = False,
    sequence: str | None = None,
    delay: int | None = None,
    plays: int = 0,
) -> None:
    # numpy takes a moment to load, so other commands do without it.
    from components.ezip.ezipc import files
    from components.ezip.ezipc.image import EzipError

    if (sequence is None) != (delay is None):
        raise FatalError("--sequence and --delay belong together")
    folder = Path(out_dir)
    options = dict(
        name=format,
        window=WINDOWS.get(soc, 2048),
        block_rows=block_rows,
        effort=int(effort),
        clear=clear_transparent,
    )
    for image in [sequence] if sequence else images:
        try:
            if sequence:
                result = files.generate_sequence(sequence, images, delay, plays, **options)
            else:
                result = files.generate(image, **options)
            folder.mkdir(parents=True, exist_ok=True)
            if binary:
                base = sequence or files.stem(image)
                (folder / f"{base}.ezip").write_bytes(result.image.data)
            else:
                for name, text in result.texts.items():
                    (folder / name).write_text(text, encoding="utf-8", newline="\n")
        except (EzipError, OSError) as error:
            raise FatalError(f"{image}: {error}") from None
        encoded = result.image
        frames = f"{encoded.frames} frames, " if encoded.frames else ""
        click.echo(
            f"{Path(image).name}: {encoded.width}x{encoded.height} {encoded.format}, {frames}"
            f"{len(encoded.data)} bytes"
        )


def register(registry: CommandRegistry) -> None:
    registry.command(
        path="ezip",
        callback=compress,
        help="Compress PNG and GIF files into C arrays or binary files for the EZIP decoder.",
        options=[
            {
                "names": ["-o", "--out-dir"],
                "type": click.Path(file_okay=False),
                "default": ".",
                "metavar": "DIRECTORY",
                "help": "Directory for the generated files. Defaults to the working directory.",
            },
            {
                "names": ["--format"],
                "type": click.Choice(FORMATS),
                "default": "auto",
                "help": "Format of the decoded pixels. auto takes the smallest one that keeps "
                "every pixel.",
            },
            {
                "names": ["--soc"],
                "type": click.Choice(sorted(WINDOWS)),
                "help": "Use the full window of one SoC. The default works on all of them.",
            },
            {
                "names": ["--block-rows"],
                "type": int,
                "default": 0,
                "help": "A power of two lets the decoder skip to the block of an area. 0 gives "
                "the smallest file.",
            },
            {
                "names": ["--effort"],
                "type": click.Choice(["1", "2", "3"]),
                "default": "2",
                "help": "1 is quick, 3 searches longest.",
            },
            {
                "names": ["--clear-transparent"],
                "is_flag": True,
                "help": "Drop the color of fully transparent pixels.",
            },
            {
                "names": ["--sequence"],
                "metavar": "NAME",
                "help": "Make one animation of this name. Each PNG file is a frame.",
            },
            {
                "names": ["--delay"],
                "type": click.IntRange(1, 65535),
                "metavar": "MS",
                "help": "Time of each frame of a sequence.",
            },
            {
                "names": ["--plays"],
                "type": click.IntRange(0),
                "default": 0,
                "help": "How often a sequence plays. 0 repeats it forever.",
            },
            {
                "names": ["--binary"],
                "is_flag": True,
                "help": "Write a .ezip file in place of C source.",
            },
        ],
        arguments=[
            {
                "names": ["images"],
                "required": True,
                "nargs": -1,
                "type": click.Path(exists=True, dir_okay=False),
            }
        ],
    )
