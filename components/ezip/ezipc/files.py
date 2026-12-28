"""The C files for an image or an animation. `icons/play.png` gives `play.ezip.c` and `play.ezip.h`,
which hold the array `ezip_play`."""

import re
from dataclasses import dataclass
from pathlib import Path

from .animation import Animation, encode_animation, read_animation
from .image import EzipError, read_png
from .stream import Encoded, encode

SUFFIXES = (".png", ".gif")
_STEM = re.compile(r"[A-Za-z][A-Za-z0-9_]*")


def stem(path):
    path = Path(path)
    if path.suffix not in SUFFIXES or not _STEM.fullmatch(path.stem):
        raise EzipError(
            f"{path.name}: an image is named <stem>.png or <stem>.gif. The stem goes into a C "
            "name, so it starts with a letter and holds only letters, digits and underscores"
        )
    return path.stem


@dataclass
class Generated:
    image: Encoded
    texts: dict  # by file name


def _no_blocks(options):
    if options.pop("block_rows", 0):
        raise EzipError("the decoder takes no blocks in an animation")
    return options


def generate(path, name="auto", **options):
    """Compress a file with the options of stream.encode(). A GIF file and a PNG file with frames
    give an animation."""
    base, data = stem(path), Path(path).read_bytes()
    animation = read_animation(data)
    if animation:
        return _texts(base, encode_animation(animation, name, **_no_blocks(options)))
    return _texts(base, encode(read_png(data), name, **options))


def generate_sequence(base, paths, delay, plays=0, name="auto", **options):
    """Compress still PNG files as the frames of an animation. `delay` is in milliseconds."""
    if not _STEM.fullmatch(base):
        raise EzipError(f"{base}: the name of an animation is a C identifier")
    if not 0 < delay <= 65535:
        raise EzipError("the delay of a frame is 1 to 65535 ms")
    pictures = [read_png(Path(path).read_bytes()) for path in paths]
    animation = Animation(pictures, [delay] * len(pictures), plays)
    return _texts(base, encode_animation(animation, name, **_no_blocks(options)))


def _texts(base, image):
    symbol, size = f"ezip_{base}", len(image.data)
    values = [f"0x{value:02x}," for value in image.data]
    lines = "\n".join("    " + " ".join(values[at : at + 16]) for at in range(0, size, 16))
    frames = f"{image.frames} frames, " if image.frames else ""
    source = (
        f'#include "{base}.ezip.h"\n\n'
        f"_Alignas(4) const uint8_t {symbol}[{size}] = {{\n{lines}\n}};\n"
    )
    header = (
        "#pragma once\n\n#include <stdint.h>\n\n"
        '#ifdef __cplusplus\nextern "C" {\n#endif\n\n'
        f"/* {image.width}x{image.height} pixels, {frames}decoded to {image.format} */\n"
        f"extern const uint8_t {symbol}[{size}];\n\n"
        "#ifdef __cplusplus\n}\n#endif\n"
    )
    return Generated(image, {f"{base}.ezip.c": source, f"{base}.ezip.h": header})
