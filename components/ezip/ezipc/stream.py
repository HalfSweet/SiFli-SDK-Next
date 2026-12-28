"""The EZIP container.

All fields are big-endian. Offsets count from the first byte of the stream.

    0   u32  size of the stream
    4   u8   0x10 for one solid stream or 0x40 for independent blocks, plus the color type
    5   u8   bits of a pixel, of a color channel or of a palette index
    6   u16  window
    8   u16  width
    10  u16  height
    12  u8   1 if the rows carry no filter byte, else 0
    13  u8   palette entries, 0 for 256 or for no palette
    14  u16  0
    16       palette: blue, green, red and alpha of each entry

A solid stream continues with deflate blocks, all with dynamic codes. Independent blocks take one
code table, and each one begins at a multiple of 4 bytes:

        u16  rows of a block
        u16  number of blocks
        u32  offset of each block
             code table without BFINAL and BTYPE
             blocks: BFINAL, BTYPE = 2, symbols

The Adler-32 of the filtered rows ends the stream. The decoder of the chips ignores it.
"""

import os
import struct
import zlib
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from dataclasses import dataclass

import numpy as np

from .deflate import (
    DISTANCE_BASE,
    DISTANCE_EXTRA,
    END,
    LENGTH_BASE,
    LENGTH_EXTRA,
    TABLE_ORDER,
    BitWriter,
    best_code,
)
from .image import LAYOUTS, OPAQUE, EzipError, convert, unfilter
from .optimize import EFFORTS, compress, estimate

HEADER = struct.Struct(">IBBHHHBBH")
SOLID, BLOCKS, INDEXED = 0x10, 0x40, 3
MAX_SIDE = 4096
PARALLEL_SIZE = 40000  # bytes of an image
FORMATS = (*LAYOUTS, "auto")


def usable_filters(width, bits, window):
    """The PNG filters that the chips undo correctly, measured on SF32LB52 and SF32LB57."""
    # SF32LB57x, with a window of 2048 bytes, keeps 1536 bytes of the row above. The chips with a
    # window of 8192 bytes fail at 4096.
    if (width * bits + 7) // 8 > (1536 if window <= 2048 else 4095):
        return (1,)
    # With several pixels in a byte, the row above is wrong from the third row on, unless the last
    # byte of a row holds a single pixel.
    if bits < 8 and width * bits % 8 != bits:
        return (0, 1)
    return (0, 1, 2, 3, 4)


@dataclass
class Samples:
    """What a stream holds in place of the pixels."""

    format: str  # of the decoded pixels
    type: int
    depth: int
    pixel: int  # bytes between a sample and its left neighbour
    palette: bytes
    rows: np.ndarray


@dataclass
class Encoded:
    format: str
    width: int
    height: int
    data: bytes
    frames: int = 0  # of an animation


def write(samples, coding, width, block_rows, window):
    """The stream for the coding of an image."""
    out = BitWriter(bytes(HEADER.size) + samples.palette)
    lookup = coding.data.tobytes()

    def tokens(block):
        for at, length, symbol in zip(
            block.at.tolist(), block.length.tolist(), block.symbol.tolist(), strict=True
        ):
            if length:
                yield length, coding.matches.distance(at, symbol, length)
            else:
                yield 0, lookup[at]

    last = len(coding.blocks) - 1
    if block_rows:
        code = best_code(sum(coding.counts), True)[1]
        table = len(out.data)
        out.data += struct.pack(">HH", block_rows, last + 1) + bytes(4 * (last + 1))
        out.table(code)
    for index, block in enumerate(coding.blocks):
        if block_rows:
            out.align(4)
            struct.pack_into(">I", out.data, table + 4 + 4 * index, len(out.data))
        out.write(int(index == last) | 2 << 1, 3)
        if not block_rows:
            code = best_code(coding.counts[index], True)[1]
            out.table(code)
        out.body(code, tokens(block))
    out.align()
    out.data += struct.pack(">I", zlib.adler32(lookup))
    HEADER.pack_into(
        out.data, 0, len(out.data), (BLOCKS if block_rows else SOLID) | samples.type,
        samples.depth, window, width, len(samples.rows), int(not coding.filtered),
        len(samples.palette) // 4 & 255, 0,
    )  # fmt: skip
    return bytes(out.data)


@dataclass
class Palette:
    depth: int  # bits of an index
    colors: np.ndarray  # each one a little-endian word of BGRA
    order: np.ndarray  # the place of each color in the stream

    def samples(self, pixels):
        """The packed indices for rows of BGRA pixels."""
        height, width = pixels.shape[0], pixels.shape[1] // 4
        values = pixels.reshape(-1, 4).copy().view("<u4").ravel()
        rank = np.empty(len(self.colors), np.uint8)
        rank[self.order] = np.arange(len(self.colors))
        shifts = np.arange(8 // self.depth)[::-1] * self.depth
        padded = np.zeros((height, -(-width * self.depth // 8) * len(shifts)), np.uint8)
        padded[:, :width] = rank[np.searchsorted(self.colors, values)].reshape(height, width)
        packed = (padded.reshape(height, -1, len(shifts)) << shifts).sum(axis=2).astype(np.uint8)
        colors = self.colors[self.order].tobytes()
        return Samples("argb8888", INDEXED, self.depth, 1, colors, packed)


def palettes(pixels):
    """Palettes for BGRA rows with up to 256 colors, of each depth and in some orders.

    The filters and the code table profit from similar indices for similar colors.
    """
    height, width = pixels.shape[0], pixels.shape[1] // 4
    values = pixels.reshape(-1, 4).copy().view("<u4").ravel()
    colors, index, counts = np.unique(values, return_inverse=True, return_counts=True)
    count = len(colors)
    if count > 256:
        return
    image = index.reshape(height, width)
    parts = colors.view(np.uint8).reshape(-1, 4).astype(int)
    luma = 114 * parts[:, 0] + 587 * parts[:, 1] + 299 * parts[:, 2]
    common = np.argsort(-counts, kind="stable")
    # Each color after the one that it touches most often.
    touches = np.zeros((count, count), np.int64)
    np.add.at(touches, (image[:, :-1], image[:, 1:]), 1)
    np.add.at(touches, (image[:-1], image[1:]), 1)
    touches += touches.T
    rest, chain = common.tolist(), []
    while rest:
        near = touches[chain[-1], rest] if chain else [0]
        chain.append(rest.pop(int(np.argmax(near)) if chain else 0))
    orders = {tuple(common.tolist()), tuple(chain), tuple(np.lexsort((luma, parts[:, 3])).tolist())}
    for depth in (2, 4, 8):  # the chips decode a depth of 1 wrong
        if count > 1 << depth:
            continue
        yield from (Palette(depth, colors, np.array(order)) for order in sorted(orders))


def direct(rgba, name, clear):
    """The samples of an image without a palette."""
    layout = LAYOUTS[name]
    return Samples(name, layout.type, layout.depth, layout.size, b"", convert(rgba, name, clear))


def formats(rgba, name, clear):
    """The formats without a palette to try."""
    if name != "auto":
        return [name]
    opaque = (rgba[:, :, 3] == 255).all()
    shown = rgba[(rgba[:, :, 3] != 0) | (not clear)]
    gray = (shown[:, 0] == shown[:, 1]).all() and (shown[:, 1] == shown[:, 2]).all()
    found = ["rgb888", "l8"] if gray else ["rgb888"]
    return found if opaque else [OPAQUE[candidate] for candidate in found]


def _candidates(rgba, name, clear):
    yield from (direct(rgba, choice, clear) for choice in formats(rgba, name, clear))
    if name in ("auto", "argb8888"):
        pixels = convert(rgba, "argb8888", clear)
        yield from (palette.samples(pixels) for palette in palettes(pixels))


def encode(rgba, name="auto", *, window=2048, block_rows=0, effort=2, clear=False, threads=None):
    """Compress RGBA pixels, an array of height x width x 4 bytes.

    `name` is a format of LAYOUTS or "auto" for the smallest one that keeps every pixel. Only the
    conversion to RGB565 and to gray loses information. The result is decoded once as a check.
    """
    height, width, _ = rgba.shape
    if not (0 < width <= MAX_SIDE and 0 < height <= MAX_SIDE):
        raise EzipError(
            f"the image has {width}x{height} pixels. EZIP takes 1 to {MAX_SIDE} on each side"
        )
    if window not in (2048, 8192):
        raise EzipError("the window is 2048 or 8192 bytes")
    if block_rows < 0 or block_rows & (block_rows - 1):
        # The chips find the first block of a window with a shift. Other heights give wrong pixels
        # and can stop the decoder of SF32LB57x until a reset of the whole chip.
        raise EzipError("the rows of a block are a power of two")
    if block_rows >= height:
        block_rows = 0
    threads = threads or min(os.cpu_count() or 1, 8)

    def options(samples):
        bits = samples.depth if samples.type == INDEXED else 8 * samples.pixel
        return samples.rows, samples.pixel, block_rows, window, usable_filters(width, bits, window)

    candidates = list(_candidates(rgba, name, clear))
    if len(candidates) > 1:  # A full search for the best two.
        candidates.sort(key=lambda samples: estimate(*options(samples)) + len(samples.palette))

    # Processes, because the search holds the interpreter lock. They take a moment to start.
    processes = min(threads, 4) if candidates[0].rows.size > PARALLEL_SIZE else 1

    def code(samples, run=map):
        coding = compress(*options(samples), EFFORTS[effort], threads // processes, run)
        data = write(samples, coding, width, block_rows, window)
        return Encoded(samples.format, width, height, data)

    if processes > 1:
        with ProcessPoolExecutor(processes) as pool, ThreadPoolExecutor(2) as pair:
            found = list(pair.map(lambda samples: code(samples, pool.map), candidates[:2]))
    else:
        found = [code(samples) for samples in candidates[:2]]
    best = min(found, key=lambda encoded: len(encoded.data))
    if decode(best.data) != convert(rgba, best.format, clear).tobytes():
        raise AssertionError("the encoder produced a wrong stream")
    return best


class _Inflater:
    """Reads deflate blocks as the chips do."""

    def __init__(self, data):
        self.data, self.at = data, 0  # in bits

    def peek(self):
        byte = self.at >> 3
        return int.from_bytes(self.data[byte : byte + 4], "little") >> (self.at & 7)

    def bits(self, count):
        value = self.peek() & ((1 << count) - 1)
        self.at += count
        if self.at > 8 * len(self.data):
            raise EzipError("the stream ends early")
        return value

    def align(self, multiple):
        size = 8 * multiple
        self.at = -(-self.at // size) * size

    @staticmethod
    def lookup(lengths):
        """The symbol and its length for the next 15 bits."""
        table, code = [None] * (1 << 15), 0
        for length in range(1, 16):
            for symbol, value in enumerate(lengths):
                if value == length:
                    if code >> length:
                        raise EzipError("invalid code")
                    first = int(f"{code:0{length}b}"[::-1], 2)
                    entries = len(range(first, 1 << 15, 1 << length))
                    table[first :: 1 << length] = [(symbol, length)] * entries
                    code += 1
            code <<= 1
        return table

    def symbol(self, table):
        entry = table[self.peek() & 0x7FFF]
        if entry is None:
            raise EzipError("invalid code")
        self.at += entry[1]
        return entry[0]

    def table(self):
        literals, distances, stored = self.bits(5) + 257, self.bits(5) + 1, self.bits(4) + 4
        sizes = [0] * 19
        for symbol in TABLE_ORDER[:stored]:
            sizes[symbol] = self.bits(3)
        codes, lengths = self.lookup(sizes), []
        while len(lengths) < literals + distances:
            symbol = self.symbol(codes)
            if symbol < 16:
                lengths.append(symbol)
            elif symbol == 16:
                if not lengths:
                    raise EzipError("invalid code table")
                lengths += [lengths[-1]] * (3 + self.bits(2))
            else:
                lengths += [0] * (3 + self.bits(3) if symbol == 17 else 11 + self.bits(7))
        if len(lengths) != literals + distances:
            raise EzipError("invalid code table")
        return self.lookup(lengths[:literals]), self.lookup(lengths[literals:])

    def symbols(self, tables, out, first, window, most):
        """Append a block to `out`. A match stays behind `first` and within the window."""
        while (symbol := self.symbol(tables[0])) != END:
            if symbol < END:
                out.append(symbol)
            else:
                symbol -= END + 1
                if symbol >= len(LENGTH_BASE):
                    raise EzipError("invalid length")
                length = int(LENGTH_BASE[symbol]) + self.bits(int(LENGTH_EXTRA[symbol]))
                symbol = self.symbol(tables[1])
                if symbol >= len(DISTANCE_EXTRA):
                    raise EzipError("invalid distance")
                distance = int(DISTANCE_BASE[symbol]) + self.bits(int(DISTANCE_EXTRA[symbol]))
                if distance > min(window, len(out) - first):
                    raise EzipError("distance out of reach")
                piece = out[len(out) - distance :][:length]
                out += (piece * -(-length // len(piece)))[:length]
            if len(out) > most:
                raise EzipError("the stream holds too many bytes")


def decode(data):
    """The pixels that a chip writes to memory. Rejects streams that the chips decode wrong."""
    if len(data) < HEADER.size + 4:
        raise EzipError("the stream ends early")
    size, kind, depth, window, width, height, plain, colors, zero = HEADER.unpack_from(data)
    mode, color = kind & 0xF0, kind & 0x0F
    depths = {layout.type: (layout.depth,) for layout in LAYOUTS.values()} | {INDEXED: (2, 4, 8)}
    known = mode in (SOLID, BLOCKS) and depth in depths.get(color, ()) and plain < 2 and not zero
    if size != len(data) or not known or not width or not height:
        raise EzipError("not an EZIP stream")
    bits = {2: 24, 4: 16, 6: 32}.get(color, depth)
    row, start = (width * bits + 7) // 8, HEADER.size
    if color == INDEXED:
        colors = colors or 256
        start += 4 * colors
    if start + 8 > size:
        raise EzipError("the stream ends early")
    palette = np.frombuffer(data[HEADER.size : start], np.uint8).reshape(-1, 4)
    line = row + (not plain)
    total, block_rows, out = height * line, height, bytearray()
    inflater = _Inflater(data[: size - 4])
    if mode == SOLID:
        inflater.at, last = 8 * start, 0
        while not last:
            last = inflater.bits(1)
            if inflater.bits(2) != 2:
                raise EzipError("the chips need dynamic codes")
            inflater.symbols(inflater.table(), out, 0, window, total)
    else:
        block_rows, count = struct.unpack_from(">HH", data, start)
        power = block_rows and not block_rows & (block_rows - 1)
        if not power or count != -(-height // block_rows) or start + 4 + 4 * count > size - 4:
            raise EzipError("invalid blocks")
        offsets = struct.unpack_from(f">{count}I", data, start + 4)
        inflater.at = 8 * (start + 4 + 4 * count)
        tables = inflater.table()
        for index, offset in enumerate(offsets):
            inflater.align(4)
            head = int(index == count - 1) | 2 << 1
            if inflater.at != 8 * offset or inflater.bits(3) != head:
                raise EzipError("invalid block")
            first = len(out)
            inflater.symbols(tables, out, first, window, min(total, first + block_rows * line))
    if len(out) != total or zlib.adler32(out) != int.from_bytes(data[size - 4 :]):
        raise EzipError("damaged stream")
    rows = np.frombuffer(out, np.uint8).reshape(height, line)
    if not plain:
        kinds, above, clean = usable_filters(width, bits, window), None, []
        for number, encoded in enumerate(rows):
            if encoded[0] not in kinds:
                raise EzipError("the chips cannot undo this filter")
            above = None if number % block_rows == 0 else above
            above = unfilter(int(encoded[0]), encoded[1:], above, max(bits // 8, 1))
            clean.append(above)
        rows = np.stack(clean)
    if color == INDEXED:
        shifts = np.arange(8 // depth)[::-1] * depth
        index = (rows[:, :, None] >> shifts & ((1 << depth) - 1)).reshape(height, -1)[:, :width]
        if index.max() >= len(palette):
            raise EzipError("palette index out of range")
        rows = palette[index]
    return rows.tobytes()
