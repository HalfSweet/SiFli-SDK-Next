"""Animations for the EZIP decoder, in the EZIPA container.

The header is that of an image with 0x50 plus the color type, see stream.py. All frames share the
pixel format, the palette and the choice of filter bytes. All fields are big-endian:

         palette
    u32  number of frames
    u32  number of plays, 0 for an endless animation
    u32  offset of each frame

A frame begins at a multiple of 4 bytes:

    u32  its number
    u32  width, height, x and y of the area that it changes
    u16  delay to the next frame as a fraction of a second: numerator, denominator
    u8   what happens to the area afterwards: 0 it stays, 1 it is cleared, 2 it is restored
    u8   0 to overwrite the area, 1 to blend with it
    u32  size of the deflate data
         one deflate block with dynamic codes. The chips stop at a second one
    u32  Adler-32 of the filtered rows
"""

import os
import struct
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass

import numpy as np

from .gif import read_gif
from .image import EzipError, convert, read_apng
from .optimize import EFFORTS, compress, estimate
from .stream import (
    HEADER,
    INDEXED,
    MAX_SIDE,
    SOLID,
    Encoded,
    decode,
    direct,
    formats,
    palettes,
    usable_filters,
    write,
)

ANIMATED = 0x50
FRAME = struct.Struct(">IIIIIHHBBI")
MAX_DELAY = 65535  # in milliseconds
SAMPLES = 4  # frames that decide on the format


@dataclass
class Animation:
    pictures: list  # RGBA, the whole picture of each frame
    delays: list  # in milliseconds
    plays: int = 0  # 0 repeats forever


def _blend(under, over):
    """Draw RGBA pixels over others, with the integer math of the PNG standard."""
    top, below = over[..., 3:].astype(np.uint32), under[..., 3:].astype(np.uint32)
    u, v = top * 255, (255 - top) * below
    total = np.maximum(u + v, 1)
    mixed = np.concatenate([(over[..., :3] * u + under[..., :3] * v) // total, total // 255], 2)
    return np.where(top == 0, under, np.where((top == 255) | (below == 0), over, mixed))


def compose(width, height, parts, plays):
    """Draw the parts of a file one after the other."""
    if not 0 < width <= MAX_SIDE or not 0 < height <= MAX_SIDE or not parts:
        raise EzipError(f"an animation has frames and 1 to {MAX_SIDE} pixels on each side")
    picture, pictures = np.zeros((height, width, 4), np.uint8), []
    for part in parts:
        rows, columns, _ = part.pixels.shape
        if part.x + columns > width or part.y + rows > height:
            raise EzipError("a frame exceeds the picture")
        area = (slice(part.y, part.y + rows), slice(part.x, part.x + columns))
        shown = picture.copy()
        shown[area] = _blend(picture[area], part.pixels) if part.over else part.pixels
        pictures.append(shown)
        if part.dispose != 2:
            picture = shown.copy()
        if part.dispose == 1:
            picture[area] = 0
    return Animation(pictures, [part.delay for part in parts], plays)


def read_animation(file):
    """The animation of a GIF or PNG file, or None for a PNG file with a still image."""
    found = read_gif(file) if file[:3] == b"GIF" else read_apng(file)
    return found and compose(*found)


def _steps(pictures, delays):
    """The area that each frame changes, as (picture, x, y, width, height, delay)."""
    steps, shown = [], None
    for number, (picture, delay) in enumerate(zip(pictures, delays, strict=True)):
        delay = min(delay, MAX_DELAY)
        height, width, _ = picture.shape
        x, y, right, bottom = 0, 0, width, height
        if shown is not None:
            rows, columns = np.nonzero((picture != shown).any(axis=2))
            if len(rows):
                x, right = int(columns.min()), int(columns.max()) + 1
                y, bottom = int(rows.min()), int(rows.max()) + 1
            elif steps[-1][-1] + delay <= MAX_DELAY:
                steps[-1][-1] += delay
                continue
            else:
                right = bottom = 1
        steps.append([number, x, y, right - x, bottom - y, delay])
        shown = picture
    return steps


def _code(samples, width, window, filtered, effort, expected):
    """One frame as a stream of its own with a single deflate block."""
    bits = samples.depth if samples.type == INDEXED else 8 * samples.pixel
    kinds = usable_filters(width, bits, window) if filtered else ()
    rows = samples.rows
    coding = compress(
        rows, samples.pixel, len(rows), window, kinds, EFFORTS[effort], 1, plain=not filtered
    )
    data = write(samples, coding, width, 0, window)
    if decode(data) != expected:
        raise AssertionError("the encoder produced a wrong stream")
    return data


def encode_animation(animation, name="auto", *, window=2048, effort=2, clear=False, threads=None):
    """Compress an animation. `name` is a format as for stream.encode().

    Each frame overwrites the area that it changes, so a player needs no blending.
    """
    if window not in (2048, 8192):
        raise EzipError("the window is 2048 or 8192 bytes")
    if not animation.pictures or not 0 <= animation.plays < 1 << 32:
        raise EzipError("an animation has frames and a number of plays")
    height, width, _ = animation.pictures[0].shape
    if any(picture.shape != (height, width, 4) for picture in animation.pictures):
        raise EzipError("the frames differ in size")
    if not 0 < width <= MAX_SIDE or not 0 < height <= MAX_SIDE:
        raise EzipError(f"an animation has 1 to {MAX_SIDE} pixels on each side")

    film = np.concatenate(animation.pictures)
    choices = [
        (choice, lambda pixels, choice=choice: direct(pixels, choice, clear))
        for choice in formats(film, name, clear)
    ]
    if name in ("auto", "argb8888"):
        choices += [
            ("argb8888", lambda pixels, palette=palette: palette.samples(
                convert(pixels, "argb8888", clear)))
            for palette in palettes(convert(film, "argb8888", clear))
        ]  # fmt: skip
    # Colors that the format cannot tell apart do not count as a change.
    seen = "argb8888" if name == "auto" else name
    views = [convert(p, seen, clear).reshape(height, width, -1) for p in animation.pictures]
    steps = _steps(views, animation.delays)
    areas = [animation.pictures[n][y : y + h, x : x + w] for n, x, y, w, h, _ in steps]
    probes = sorted({int(at) for at in np.linspace(0, len(steps) - 1, SAMPLES)})

    def cost(choice):
        total = 0
        for at in probes:
            samples = choice[1](areas[at])
            bits = samples.depth if samples.type == INDEXED else 8 * samples.pixel
            kinds = usable_filters(areas[at].shape[1], bits, window)
            total += estimate(samples.rows, samples.pixel, 0, window, kinds)
        return total + len(samples.palette)

    choices = sorted(choices, key=cost)[:2] if len(choices) > 1 else choices
    threads = threads or min(os.cpu_count() or 1, 8)
    # Processes, because the search holds the interpreter lock.
    pool = ProcessPoolExecutor(threads) if threads > 1 else None
    try:
        run = pool.map if pool else map

        def code(jobs):
            """Streams for (choice, filtered, frame)."""
            work = [
                (choice[1](areas[at]), areas[at].shape[1], window, filtered, effort,
                 convert(areas[at], choice[0], clear).tobytes())
                for choice, filtered, at in jobs
            ]  # fmt: skip
            return list(run(_code, *zip(*work, strict=True))) if work else []

        trials = [(choice, filtered) for choice in choices for filtered in (False, True)]
        found = code([(*trial, at) for trial in trials for at in probes])
        found = [found[n : n + len(probes)] for n in range(0, len(found), len(probes))]
        best = min(range(len(trials)), key=lambda n: sum(map(len, found[n])))
        rest = [at for at in range(len(steps)) if at not in probes]
        streams = dict(zip(probes, found[best], strict=True))
        streams |= zip(rest, code([(*trials[best], at) for at in rest]), strict=True)
    finally:
        if pool:
            pool.shutdown()

    first = streams[0]
    start = HEADER.size + len(trials[best][0][1](areas[0][:1, :1]).palette)
    out = bytearray(first[:start]) + struct.pack(">II", len(steps), animation.plays)
    table = len(out)
    out += bytes(4 * len(steps))
    for number, (_, x, y, columns, rows, delay) in enumerate(steps):
        struct.pack_into(">I", out, table + 4 * number, len(out))
        data = streams[number][start:]
        out += FRAME.pack(number, columns, rows, x, y, delay, 1000, 0, 0, len(data) - 4) + data
        out += bytes(-len(out) % 4)
    _, kind, depth, _, _, _, plain, colors, _ = HEADER.unpack_from(first)
    HEADER.pack_into(
        out, 0, len(out), ANIMATED | kind & 15, depth, window, width, height, plain, colors, 0
    )
    return Encoded(trials[best][0][0], width, height, bytes(out), len(steps))


@dataclass
class Frame:
    x: int
    y: int
    width: int
    height: int
    delay: int  # in milliseconds
    dispose: int
    blend: int
    pixels: bytes  # as the chip writes them to memory


def decode_animation(data):
    """The frames and the number of plays."""
    if len(data) < HEADER.size + 8:
        raise EzipError("the stream ends early")
    size, kind, depth, window, width, height, plain, colors, _ = HEADER.unpack_from(data)
    if size != len(data) or kind & 0xF0 != ANIMATED:
        raise EzipError("not an animation")
    at = HEADER.size + (4 * (colors or 256) if kind & 15 == INDEXED else 0)
    count, plays = struct.unpack_from(">II", data, at) if at + 8 <= size else (0, 0)
    if not count or at + 8 + 4 * count > size:
        raise EzipError("invalid frames")
    frames = []
    for number, offset in enumerate(struct.unpack_from(f">{count}I", data, at + 8)):
        if offset % 4 or not at + 8 + 4 * count <= offset <= size - FRAME.size:
            raise EzipError("invalid frame")
        found, columns, rows, x, y, delay, unit, dispose, blend, length = FRAME.unpack_from(
            data, offset
        )
        body = data[offset + FRAME.size :][: length + 4]
        inside = x + columns <= width and y + rows <= height and len(body) == length + 4
        if found != number or not inside or dispose > 2 or blend > 1 or not body[0] & 1:
            raise EzipError("invalid frame")
        total = at + len(body)
        head = HEADER.pack(total, SOLID | kind & 15, depth, window, columns, rows, plain, colors, 0)
        pixels = decode(head + data[HEADER.size : at] + body)
        delay = round(1000 * delay / (unit or 100))
        frames.append(Frame(x, y, columns, rows, delay, dispose, blend, pixels))
    return frames, plays
