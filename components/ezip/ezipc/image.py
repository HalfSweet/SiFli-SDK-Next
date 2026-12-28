"""PNG files and the pixel layouts that the EZIP decoder writes to memory."""

import struct
import zlib
from dataclasses import dataclass

import numpy as np


class EzipError(ValueError):
    """An image or an option that EZIP cannot take."""


@dataclass(frozen=True)
class Layout:
    type: int  # of the stream: a PNG color type, or 8 and 12 for the 565 formats
    depth: int
    size: int  # bytes of a pixel


@dataclass
class Part:
    """What one frame of an animation file draws."""

    x: int
    y: int
    pixels: np.ndarray  # RGBA
    delay: int  # in milliseconds
    dispose: int  # 1 clears the area afterwards, 2 restores it
    over: bool  # blend with the picture in place of overwriting it


# Colors are stored blue first, RGB565 as a little-endian halfword, alpha last.
LAYOUTS = {
    "rgb565": Layout(8, 16, 2),
    "argb8565": Layout(12, 24, 3),
    "rgb888": Layout(2, 8, 3),
    "argb8888": Layout(6, 8, 4),
    "l8": Layout(0, 8, 1),
    "a8": Layout(0, 8, 1),
    "al88": Layout(4, 8, 2),
}
OPAQUE = {"rgb565": "argb8565", "rgb888": "argb8888", "l8": "al88"}


def unfilter(kind, line, above, pixel):
    """Undo a PNG filter. `above` is None for a row of zeros."""
    if above is None:
        above = np.zeros_like(line)
    if kind == 0:
        return line
    if kind == 1:
        padded = np.zeros(-(-len(line) // pixel) * pixel, np.uint8)
        padded[: len(line)] = line
        summed = np.add.accumulate(padded.reshape(-1, pixel), axis=0, dtype=np.uint8)
        return summed.ravel()[: len(line)]
    if kind == 2:
        return line + above
    if kind > 4:
        raise EzipError("invalid filter")
    out, up = [0] * pixel + line.tolist(), [0] * pixel + above.tolist()
    for at in range(pixel, len(out)):
        a, b, c = out[at - pixel], up[at], up[at - pixel]
        if kind == 3:
            guess = (a + b) >> 1
        else:
            to_a, to_b, to_c = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            guess = a if to_a <= to_b and to_a <= to_c else b if to_b <= to_c else c
        out[at] = (out[at] + guess) & 255
    return np.array(out[pixel:], np.uint8)


def _chunks(file):
    if file[:8] != b"\x89PNG\r\n\x1a\n":
        raise EzipError("not a PNG file")
    at = 8
    while True:
        if len(file) - at < 12:
            raise EzipError("the PNG file ends early")
        size, kind = struct.unpack_from(">I4s", file, at)
        body = file[at + 8 : at + 8 + size]
        if len(file) - at - 12 < size:
            raise EzipError("the PNG file ends early")
        if zlib.crc32(kind + body) != int.from_bytes(file[at + 8 + size : at + 12 + size]):
            raise EzipError("damaged PNG file")
        yield kind, body
        at += 12 + size
        if kind == b"IEND":
            return


def read_png(file):
    """RGBA pixels of a PNG file of any color type and depth. 16-bit samples keep the high byte."""
    header, palette, clear, data = None, b"", b"", b""
    for kind, body in _chunks(file):
        if kind == b"IHDR" and len(body) == 13:
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            clear = body
        elif kind == b"IDAT":
            data += body
    return _pixels(header, palette, clear, data)


def read_apng(file):
    """The size, the parts to draw and the number of plays, 0 for an endless animation. None for a
    PNG file without an animation."""
    header, palette, clear, plays, frames = None, b"", b"", None, []
    for kind, body in _chunks(file):
        if kind == b"IHDR" and len(body) == 13:
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            clear = body
        elif kind == b"acTL" and len(body) == 8:
            plays = struct.unpack(">II", body)[1]
        elif kind == b"fcTL" and len(body) == 26:
            frames.append([struct.unpack(">IIIIIHHBB", body), b""])
        elif kind == b"IDAT" and frames:  # else the still image is no part of the animation
            frames[-1][1] += body
        elif kind == b"fdAT" and frames:
            frames[-1][1] += body[4:]
    if plays is None:
        return None
    if not header or not frames:
        raise EzipError("the PNG file has no frames")
    parts = []
    for (_, width, height, x, y, count, unit, dispose, blend), data in frames:
        pixels = _pixels((width, height, *header[2:]), palette, clear, data)
        parts.append(Part(x, y, pixels, round(1000 * count / (unit or 100)), dispose, blend == 1))
    return *header[:2], parts, plays


def _pixels(header, palette, clear, data):
    if not header:
        raise EzipError("the PNG file has no header")
    width, height, depth, color, method, filters, interlaced = header
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(color)
    depths = {0: (1, 2, 4, 8, 16), 3: (1, 2, 4, 8)}.get(color, (8, 16))
    if not channels or depth not in depths or method or filters or interlaced > 1:
        raise EzipError("unsupported PNG header")
    if not width or not height:
        raise EzipError("the image is empty")
    whole = ((0, 0, 1, 1),)
    adam7 = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2),
             (0, 1, 1, 2))  # fmt: skip
    passes = [
        (x, y, dx, dy, len(range(x, width, dx)), len(range(y, height, dy)))
        for x, y, dx, dy in (adam7 if interlaced else whole)
    ]
    bits = depth * channels
    total = sum(rows * ((columns * bits + 7) // 8 + 1) for *_, columns, rows in passes if columns)
    try:
        decoder = zlib.decompressobj()
        raw = np.frombuffer(decoder.decompress(data, total + 1), np.uint8)
    except zlib.error as error:
        raise EzipError(f"damaged PNG file: {error}") from None
    if len(raw) != total or not decoder.eof:
        raise EzipError("wrong size of the PNG data")

    samples = np.zeros((height, width, channels), np.uint16)
    at = 0
    for x, y, dx, dy, columns, rows in passes:
        if not columns:
            continue
        size, above = (columns * bits + 7) // 8, None
        for row in range(rows):
            line = raw[at + 1 : at + 1 + size]
            above = unfilter(int(raw[at]), line, above, max(bits // 8, 1))
            at += 1 + size
            if depth == 16:
                values = above.view(">u2")
            elif depth == 8:
                values = above
            else:
                packed = np.unpackbits(above).reshape(-1, depth)
                values = packed @ (1 << np.arange(depth)[::-1])
            values = values[: columns * channels].reshape(columns, channels)
            samples[y + row * dy, x::dx] = values
    return _to_rgba(samples, depth, color, palette, clear)


def _to_rgba(samples, depth, color, palette, clear):
    height, width, _ = samples.shape
    out = np.full((height, width, 4), 255, np.uint8)
    if color == 3:
        colors = np.full((len(palette) // 3, 4), 255, np.uint8)
        colors[:, :3] = np.frombuffer(palette[: len(colors) * 3], np.uint8).reshape(-1, 3)
        colors[: len(clear), 3] = np.frombuffer(clear[: len(colors)], np.uint8)
        if samples.max() >= len(colors):
            raise EzipError("PNG palette index out of range")
        return colors[samples[:, :, 0]]
    most = (1 << depth) - 1
    scaled = samples >> 8 if depth == 16 else samples.astype(np.uint32) * 255 // most
    out[:, :, :3] = scaled[:, :, :3] if color & 2 else scaled[:, :, :1]
    if color & 4:
        out[:, :, 3] = scaled[:, :, -1]
    elif clear:
        count = 3 if color & 2 else 1
        if len(clear) != 2 * count:
            raise EzipError("invalid PNG transparency")
        out[(samples == np.frombuffer(clear, ">u2")).all(axis=2), 3] = 0
    return out


def convert(rgba, name, clear=False):
    """Bytes of each row in a format. RGB565 keeps the high bits of each color, like LVGL.

    `clear` drops the color of pixels with an alpha of zero.
    """
    if name in OPAQUE and (rgba[:, :, 3] != 255).any():
        raise EzipError(
            f"the image has transparent pixels, which {name} cannot hold. Use {OPAQUE[name]}"
        )
    if clear:
        rgba = np.where(rgba[:, :, 3:] == 0, 0, rgba).astype(np.uint8)
    r, g, b, a = (rgba[:, :, n].astype(np.uint32) for n in range(4))
    if "565" in name:
        value = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
        planes = [value & 255, value >> 8]
    elif name in ("rgb888", "argb8888"):
        planes = [b, g, r]
    else:
        planes = [(299 * r + 587 * g + 114 * b + 500) // 1000] if name != "a8" else []
    if name.startswith("a"):
        planes.append(a)
    return np.stack(planes, axis=2).astype(np.uint8).reshape(len(rgba), -1)
